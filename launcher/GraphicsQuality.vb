Imports System.Text.Json
Imports System.Windows.Forms
Imports System.Xml

' F1 2020's graphics quality options and detail presets, from data/graphics-options.json, which
' tools/extract_graphics_options.py builds from the game's own hardware_settings_options.xml (read from the running
' game's memory: game.dat is encrypted; docs/research/graphics-options.md). A choice writes exactly the attributes
' the game's own option writes; everything else in the graphics file is left alone. DIRT3VR's GraphicsCatalog
' (itself GRID2VR's), for F1 2020's file.
Public NotInheritable Class GraphicsCatalog
    Public Class Choice
        Public Property Id As String = ""
        Public Property Label As String = ""
        ' "element@attribute" -> value.
        Public Property Attributes As New Dictionary(Of String, String)
    End Class

    Public Class Category
        Public Property Field As String = ""
        Public Property GameCategory As String = ""
        Public Property Label As String = ""
        Public Property [Default] As String = ""
        ' What the option mostly costs: "gpu", "cpu" or "both" (for Recommend for this PC).
        Public Property Cost As String = "gpu"
        Public Property Choices As New List(Of Choice)

        Public Function Find(id As String) As Choice
            Return Choices.FirstOrDefault(Function(choice) choice.Id = id)
        End Function
    End Class

    Public Class Preset
        Public Property Id As String = ""
        Public Property Label As String = ""
        Public Property Values As New Dictionary(Of String, String)
    End Class

    Public Property Schema As Integer
    Public Property Categories As New List(Of Category)
    Public Property Presets As New List(Of Preset)

    Private Shared ReadOnly Loaded As New Lazy(Of GraphicsCatalog)(AddressOf LoadEmbedded)

    ' The catalog shipped inside the launcher.
    Public Shared ReadOnly Property Current As GraphicsCatalog
        Get
            Return Loaded.Value
        End Get
    End Property

    Private Shared Function LoadEmbedded() As GraphicsCatalog
        Using stream = GetType(GraphicsCatalog).Assembly.GetManifestResourceStream("F12020VR.graphics-options.json")
            If stream Is Nothing Then Throw New IOException("The graphics options catalog is missing from this launcher build.")
            Using reader As New StreamReader(stream)
                Return Parse(reader.ReadToEnd())
            End Using
        End Using
    End Function

    Public Shared Function Parse(json As String) As GraphicsCatalog
        Dim catalog = JsonSerializer.Deserialize(Of GraphicsCatalog)(json, New JsonSerializerOptions With {.PropertyNameCaseInsensitive = True})
        If catalog Is Nothing OrElse catalog.Schema <> 1 OrElse catalog.Categories.Count = 0 Then Throw New IOException("Unsupported graphics options catalog.")
        For Each category In catalog.Categories
            If category.Field = "" OrElse category.Choices.Count = 0 OrElse category.Find(category.Default) Is Nothing Then Throw New IOException("Invalid graphics category: " & category.Field)
            For Each choice In category.Choices
                For Each key In choice.Attributes.Keys
                    Dim parts = key.Split("@"c)
                    If parts.Length <> 2 OrElse parts(0) = "" OrElse parts(1) = "" OrElse parts(0).Contains("/"c) Then Throw New IOException("Invalid graphics attribute: " & key)
                Next
            Next
        Next
        For Each preset In catalog.Presets
            For Each value In preset.Values
                Dim category = catalog.Categories.FirstOrDefault(Function(item) item.Field = value.Key)
                If category Is Nothing OrElse category.Find(value.Value) Is Nothing Then Throw New IOException("Invalid graphics preset: " & preset.Id)
            Next
        Next
        Return catalog
    End Function

    Public Function CategoryOf(name As String) As Category
        Return Categories.FirstOrDefault(Function(item) item.Field = name)
    End Function

    ' Choices in catalog order, without "Game setting" entries, so equal choices serialize equally.
    Public Function Normalize(choices As IDictionary(Of String, String)) As Dictionary(Of String, String)
        Dim result As New Dictionary(Of String, String)
        If choices Is Nothing Then Return result
        For Each pair In choices
            Dim category = CategoryOf(pair.Key)
            If category Is Nothing Then Throw New IOException("Unknown graphics option: " & pair.Key)
            If pair.Value <> "game" AndAlso category.Find(pair.Value) Is Nothing Then Throw New IOException("Choose a listed value for " & category.Label & ".")
        Next
        For Each category In Categories
            Dim value As String = Nothing
            If choices.TryGetValue(category.Field, value) AndAlso value <> "game" Then result.Add(category.Field, value)
        Next
        Return result
    End Function

    ' The preset whose values these are exactly; Nothing for "Game settings" (no choices) or Custom. Extra presets are
    ' checked first.
    Public Function MatchingPreset(choices As IDictionary(Of String, String), Optional extra As IEnumerable(Of Preset) = Nothing) As Preset
        Dim normalized = Normalize(choices)
        If normalized.Count = 0 Then Return Nothing
        Return If(extra, Enumerable.Empty(Of Preset)()).Concat(Presets).FirstOrDefault(Function(preset) preset.Values.Count = normalized.Count AndAlso preset.Values.All(Function(value) normalized.ContainsKey(value.Key) AndAlso normalized(value.Key) = value.Value))
    End Function

    ' The catalog's presets are F12020VR's VR presets (tools/extract_graphics_options.py), lightest last.
    Public Function PresetById(id As String) As Preset
        Return Presets.FirstOrDefault(Function(preset) preset.Id = id)
    End Function

    Public Const VrBalancedId As String = "vrbalanced"

    ' The graphics file changes for these choices, in catalog order.
    Public Function Changes(choices As IDictionary(Of String, String)) As List(Of GraphicsChange)
        Dim result As New List(Of GraphicsChange)
        For Each pair In Normalize(choices)
            For Each written In CategoryOf(pair.Key).Find(pair.Value).Attributes
                Dim parts = written.Key.Split("@"c)
                result.Add(New GraphicsChange With {.Element = parts(0), .Attribute = parts(1), .Applied = written.Value})
            Next
        Next
        Return result
    End Function

    ' What the game's graphics file holds now, as catalog choices: a category whose attributes all match one of its
    ' choices; categories matching none are left out (the game's own custom values).
    Public Function GameValues(document As XmlDocument) As Dictionary(Of String, String)
        Dim result As New Dictionary(Of String, String)
        For Each category In Categories
            For Each choice In category.Choices
                If choice.Attributes.All(Function(written)
                                             Dim parts = written.Key.Split("@"c)
                                             Dim node = GraphicsXml.Find(document, parts(0))
                                             Return node IsNot Nothing AndAlso node.GetAttribute(parts(1)) = written.Value
                                         End Function) Then
                    result(category.Field) = choice.Id
                    Exit For
                End If
            Next
        Next
        Return result
    End Function

    ' GameValues for the game's graphics file now; empty when it is missing or unreadable (nothing is known of it).
    Public Function ReadGame(context As InstallContext) As Dictionary(Of String, String)
        Try
            SafeFiles.NoLinks(context.GraphicsPath)
            If Not File.Exists(context.GraphicsPath) Then Return New Dictionary(Of String, String)
            Return GameValues(GraphicsXml.Read(File.ReadAllBytes(context.GraphicsPath)))
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is XmlException
            Return New Dictionary(Of String, String)
        End Try
    End Function

    ' The game's settings with the chosen ones over them: what a session runs with.
    Public Function Effective(game As IDictionary(Of String, String), choices As IDictionary(Of String, String)) As Dictionary(Of String, String)
        Dim result As New Dictionary(Of String, String)(If(game, New Dictionary(Of String, String)))
        For Each pair In Normalize(choices)
            result(pair.Key) = pair.Value
        Next
        Return Categories.Where(Function(c) result.ContainsKey(c.Field)).ToDictionary(Function(c) c.Field, Function(c) result(c.Field))
    End Function

    ' "Shadows:high,Crowd:medium" for session.txt, in catalog order; Parse reads it back.
    Public Function Format(values As IDictionary(Of String, String)) As String
        Return String.Join(",", Categories.Where(Function(c) values.ContainsKey(c.Field)).Select(Function(c) c.Field & ":" & values(c.Field)))
    End Function

    Public Function ParseValues(text As String) As Dictionary(Of String, String)
        Dim result As New Dictionary(Of String, String)
        For Each item In If(text, "").Split(","c, StringSplitOptions.RemoveEmptyEntries)
            Dim parts = item.Split(":"c)
            If parts.Length <> 2 Then Return Nothing
            Dim category = CategoryOf(parts(0))
            If category Is Nothing OrElse category.Find(parts(1)) Is Nothing Then Return Nothing
            result(parts(0)) = parts(1)
        Next
        Return result
    End Function
End Class

' One set of quality controls: a preset picker and a dropdown per option. The first entry of each leaves the game's
' own setting (its current value is shown beside it). DIRT3VR's QualityChoices.
Public NotInheritable Class QualityChoices
    Private ReadOnly preset As ComboBox
    Private ReadOnly boxes As New Dictionary(Of String, ComboBox)
    Private ReadOnly choices As New List(Of GraphicsCatalog.Preset) ' Picker entries between the first and Custom.
    Private updating As Boolean
    ' Raised just before a preset replaces the options (the launcher keeps an Undo copy).
    Public Event PresetApplying()
    ' Raised when the player changes a single option.
    Public Event OptionEdited()

    Public Sub New(parent As Control, owner As Control, namePrefix As String, Optional extraPresets As IEnumerable(Of GraphicsCatalog.Preset) = Nothing)
        Dim catalog = GraphicsCatalog.Current
        preset = New ComboBox With {.Name = namePrefix & "Preset", .DropDownStyle = ComboBoxStyle.DropDownList, .AccessibleName = "VR quality preset"}
        preset.Items.Add("Game settings")
        choices.AddRange(If(extraPresets, Enumerable.Empty(Of GraphicsCatalog.Preset)()))
        choices.AddRange(catalog.Presets)
        For Each item In choices
            preset.Items.Add(item.Label)
        Next
        preset.Items.Add("Custom")
        LauncherLayout.StyleChoice(preset, owner)
        LauncherLayout.Field(parent, "Preset", preset)
        For Each category In catalog.Categories
            Dim box As New ComboBox With {.Name = namePrefix & category.Field, .DropDownStyle = ComboBoxStyle.DropDownList, .AccessibleName = category.Label}
            box.Items.Add("Game setting")
            For Each choice In category.Choices
                box.Items.Add(choice.Label)
            Next
            LauncherLayout.StyleChoice(box, owner)
            LauncherLayout.Field(parent, category.Label, box)
            boxes.Add(category.Field, box)
            AddHandler box.SelectedIndexChanged, Sub()
                                                     If updating Then Return
                                                     ShowPreset()
                                                     RaiseEvent OptionEdited()
                                                 End Sub
        Next
        AddHandler preset.SelectedIndexChanged, Sub() PresetChosen()
        Values = Nothing
    End Sub

    ' The game's own current values, shown in each option's first entry ("Game setting (High)").
    Public Sub ShowGame(game As IDictionary(Of String, String))
        Dim catalog = GraphicsCatalog.Current
        updating = True
        Try
            For Each category In catalog.Categories
                Dim value As String = Nothing
                Dim label = If(game IsNot Nothing AndAlso game.TryGetValue(category.Field, value), category.Find(value)?.Label, Nothing)
                ' Replacing an entry can clear a selection on it: the selection is put back.
                Dim box = boxes(category.Field), selected = box.SelectedIndex
                box.Items(0) = If(label Is Nothing, "Game setting", "Game setting (" & label & ")")
                box.SelectedIndex = selected
            Next
        Finally
            updating = False
        End Try
    End Sub

    ' The chosen options in catalog order; options left on the first entry are absent.
    Public Property Values As Dictionary(Of String, String)
        Get
            Dim result As New Dictionary(Of String, String)
            For Each category In GraphicsCatalog.Current.Categories
                Dim index = boxes(category.Field).SelectedIndex
                If index > 0 Then result.Add(category.Field, category.Choices(index - 1).Id)
            Next
            Return result
        End Get
        Set(value As Dictionary(Of String, String))
            updating = True
            Try
                For Each category In GraphicsCatalog.Current.Categories
                    Dim chosen As String = Nothing
                    Dim index = If(value IsNot Nothing AndAlso value.TryGetValue(category.Field, chosen), category.Choices.FindIndex(Function(item) item.Id = chosen), -1)
                    boxes(category.Field).SelectedIndex = index + 1
                Next
            Finally
                updating = False
            End Try
            ShowPreset()
        End Set
    End Property

    ' The picker's current entry: "" for Game settings, a preset id, or "custom".
    Public ReadOnly Property PresetId As String
        Get
            Dim index = preset.SelectedIndex
            Return If(index <= 0, "", If(index <= choices.Count, choices(index - 1).Id, "custom"))
        End Get
    End Property

    ' Selects a picker entry by preset id ("" for Game settings), as if chosen by the player.
    Public Sub ChoosePreset(id As String)
        Dim index = If(id = "", 0, choices.FindIndex(Function(item) item.Id = id) + 1)
        If index < 0 Then Throw New ArgumentException("Unknown graphics preset.")
        If preset.SelectedIndex = index Then PresetChosen() Else preset.SelectedIndex = index
    End Sub

    Private Sub PresetChosen()
        If updating Then Return
        Dim index = preset.SelectedIndex
        If index > choices.Count Then Return ' Custom keeps the individual choices.
        RaiseEvent PresetApplying()
        Values = If(index = 0, New Dictionary(Of String, String), New Dictionary(Of String, String)(choices(index - 1).Values))
    End Sub

    ' The picker names the preset the options match, or Custom.
    Private Sub ShowPreset()
        Dim current = Values
        Dim match = GraphicsCatalog.Current.MatchingPreset(current, choices)
        updating = True
        Try
            preset.SelectedIndex = If(current.Count = 0, 0, If(match Is Nothing, choices.Count + 1, choices.IndexOf(match) + 1))
        Finally
            updating = False
        End Try
    End Sub
End Class
