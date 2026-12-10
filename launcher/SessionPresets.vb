Imports System.Globalization
Imports System.Text
Imports System.Text.RegularExpressions
Imports System.Xml

' The launcher's driving controls in a session (docs/research/driving-controls.md). F1 2020 builds each connected
' device's preset control schemes from its file in <game>\actionmaps: GameDeviceDataLoader lists the folder when the
' game starts and parses the files whose <Device typeid> matches a connected device type (RVA c3bd70 in
' F1_2020_dx12.exe). So for each device with launcher bindings or force feedback, the session rewrites that device's
' file: every <ActionMap> in it (a wheel base's file holds one per rim) gets the launcher's bindings in place of those
' actions' stock inputs, and <ForceFeedback> the launcher's values. Only those parts change; every other byte of the
' file stays (seven stock files are not well-formed XML, which F1 2020's own parser accepts). SessionFiles journals the
' files and restores them after the game closes. A DirectInput wheel, pedal set or shifter F1 2020 has no preset for
' gets one added for the session (f12020vr_<pidvid>.xml: the launcher's bindings and force feedback only), which the
' loader reads like its own files (docs/research/driving-controls.md); restore deletes it. A device with force feedback
' but no bindings keeps F1 2020's default for it (an added preset would drop the default's bindings) and is named in
' session.txt. Takes DIRT3VR's launcher/SessionActionMaps.vb (8b14acf) approach; F1 2020's files differ.
Public NotInheritable Class SessionPresets
    Public Const MaxFiles As Integer = 512
    Public Const MaxFileBytes As Integer = 1048576

    Public NotInheritable Class PresetFile
        ' The file name in actionmaps.
        Public Property Name As String = ""
        Public Property Device As String = ""
        Public Property Original As Byte()
        Public Property Applied As Byte()
        Public Property Actions As Integer
        Public Property Feedback As Boolean
        ' A preset the session adds (no Original): restore deletes it.
        Public Property Added As Boolean
    End Class

    Public ReadOnly Property Files As New List(Of PresetFile)
    ' Devices with launcher bindings or force feedback that F1 2020 has no preset file for.
    Public ReadOnly Property Unmatched As New List(Of String)
    ' The DirectInput instances the bindings in the written presets were made on, by product:
    ' "{product}={instance},{instance};{product}={instance}" (F12020VR_WHEELS, src/wheel_rule.h). F1 2020 gives a preset to
    ' every controller of its product, and a wheel base can be two of them (a Fanatec CSL DD is "FANATEC Wheel" twice):
    ' the session shows the game only the bound ones.
    Public Property Wheels As String = ""

    Private Shared ReadOnly DeviceTag As New Regex("<Device\s+name=""[^""<>]{1,64}""\s+typeid=""(?<type>[^""<>]{1,64})""", RegexOptions.CultureInvariant)
    Private Shared ReadOnly MapBlock As New Regex("(?<open><ActionMap\b[^>]*>)(?<body>.*?)(?<indent>[ \t]*)</ActionMap>", RegexOptions.CultureInvariant Or RegexOptions.Singleline)
    Private Shared ReadOnly FeedbackBlock As New Regex("<ForceFeedback>(?<body>.*?)</ForceFeedback>", RegexOptions.CultureInvariant Or RegexOptions.Singleline)
    ' A DirectInput product GUID, as F1 2020's wheel and pedal presets name their device ({PIDVID-0000-0000-0000-PIDVID}).
    Private Shared ReadOnly DirectInputType As New Regex("\A\{[0-9A-Fa-f]{8}-0000-0000-0000-504944564944\}\z", RegexOptions.CultureInvariant)
    Public Const AddedPrefix As String = "f12020vr_"
    Private Shared ReadOnly SafeFileName As New Regex("\A[A-Za-z0-9_\-.]{1,96}\.xml\z", RegexOptions.CultureInvariant Or RegexOptions.IgnoreCase)
    ' F1 2020's own <ForceFeedback> element names; the game reads Understeer as both UnderstearEnhance (its files' spelling)
    ' and UndersteerEnhance.
    Public Shared ReadOnly FeedbackElements As String() = {"Strength", "OnTrack", "Rumblestrip", "OffTrack", "WheelWeight", "UnderstearEnhance"}

    Private Sub New()
    End Sub

    Public Shared Function Empty() As SessionPresets
        Return New SessionPresets()
    End Function

    ' The rewritten preset files for these controls, from the game's actionmaps folder.
    Public Shared Function Build(controls As DrivingControls, folder As String) As SessionPresets
        Dim result As New SessionPresets()
        If controls Is Nothing OrElse Not controls.Applies Then Return result
        controls.Validate()
        Dim byType = Index(folder)
        For Each device In controls.Devices()
            Dim file As (Name As String, Bytes As Byte()) = Nothing
            Dim bindings = controls.Bindings.Where(Function(b) String.Equals(b.DeviceType, device.Type, StringComparison.OrdinalIgnoreCase)).
                GroupBy(Function(b) b.Action).Select(Function(g) g.First()).ToList()
            Dim feedback = controls.FeedbackFor(device.Type)
            Dim written = byType.ContainsKey(device.Type) OrElse (CanAdd(device.Type) AndAlso bindings.Count > 0)
            If written AndAlso CanAdd(device.Type) AndAlso bindings.Count > 0 Then
                Dim instances = controls.Bindings.Where(Function(b) String.Equals(b.DeviceType, device.Type, StringComparison.OrdinalIgnoreCase)).
                    Select(Function(b) b.DeviceId.ToUpperInvariant()).Distinct().ToList()
                result.Wheels &= If(result.Wheels = "", "", ";") & device.Type.ToUpperInvariant() & "=" & String.Join(",", instances)
            End If
            If byType.TryGetValue(device.Type, file) Then
                result.Files.Add(New PresetFile With {.Name = file.Name, .Device = device.Name, .Original = file.Bytes, .Applied = Rewrite(file.Bytes, bindings, feedback),
                                                      .Actions = bindings.Count, .Feedback = feedback IsNot Nothing})
            ElseIf CanAdd(device.Type) AndAlso bindings.Count > 0 Then
                Dim added = AddedPreset(device.Type, device.Name)
                result.Files.Add(New PresetFile With {.Name = added.Name, .Device = device.Name, .Applied = Rewrite(added.Bytes, bindings, feedback),
                                                      .Actions = bindings.Count, .Feedback = feedback IsNot Nothing, .Added = True})
            Else
                result.Unmatched.Add(device.Name)
            End If
        Next
        Return result
    End Function

    ' Whether a session can add a preset for a device F1 2020 has none for: DirectInput wheels, pedals and shifters
    ' (keyboard, Xbox and PlayStation pads always have F1 2020's own).
    Public Shared Function CanAdd(type As String) As Boolean
        Return type IsNot Nothing AndAlso DirectInputType.IsMatch(type)
    End Function

    ' The preset a session adds for a DirectInput device without one, before the bindings go in: the layout of F1 2020's
    ' own pedal presets (one action map, priority 5), named after the device's PIDVID, and no force feedback values (the
    ' game's defaults, as for its Simucube presets) unless the launcher sets them. ASCII only, CRLF as the stock files.
    Public Shared Function AddedPreset(type As String, deviceName As String) As (Name As String, Bytes As Byte())
        If Not CanAdd(type) Then Throw New ArgumentException("Not a DirectInput product GUID.", NameOf(type))
        Dim id = AddedPrefix & type.Substring(1, 8).ToLowerInvariant()
        Dim shown As New StringBuilder()
        For Each c In If(deviceName, "")
            If shown.Length < 64 AndAlso c >= " "c AndAlso c <= "~"c AndAlso c <> """"c AndAlso c <> "<"c AndAlso c <> ">"c AndAlso c <> "&"c Then shown.Append(c)
        Next
        Dim display = If(shown.ToString().Trim() = "", "DirectInput device", shown.ToString().Trim())
        Dim text = "<!-- Added by F12020VR for one session: F1 2020 has no preset of its own for this device. The launcher's driving controls; removed when the game closes. -->" & vbCrLf &
                   "<Device name=""" & id & """ typeid=""" & type.ToUpperInvariant() & """ display=""" & display & """>" & vbCrLf &
                   "    <ActionMaps>" & vbCrLf &
                   "        <ActionMap actionMapName=""" & id & """ deviceName=""" & type.ToUpperInvariant() & """ deviceDisplayKey=""" & display & """ priority=""5"">" & vbCrLf &
                   "        </ActionMap>" & vbCrLf &
                   "    </ActionMaps>" & vbCrLf &
                   "</Device>" & vbCrLf
        Check(text)
        Return (id & ".xml", Encoding.ASCII.GetBytes(text))
    End Function

    ' The preset files by typeid (keyboard, xinput_pad, a DirectInput product GUID); the first file wins on a repeat,
    ' as in ControllerPresets.
    Public Shared Function Index(folder As String) As Dictionary(Of String, (Name As String, Bytes As Byte()))
        Dim result As New Dictionary(Of String, (Name As String, Bytes As Byte()))(StringComparer.OrdinalIgnoreCase)
        SafeFiles.NoLinks(folder)
        If Not Directory.Exists(folder) Then Throw New IOException("F1 2020's actionmaps folder is missing (" & folder & "). Verify the game files in Steam.")
        For Each path In Directory.EnumerateFiles(folder, "*.xml").OrderBy(Function(f) f, StringComparer.OrdinalIgnoreCase).Take(MaxFiles)
            Dim name = IO.Path.GetFileName(path)
            If Not SafeFileName.IsMatch(name) OrElse New FileInfo(path).Length > MaxFileBytes Then Continue For
            SafeFiles.NoLinks(path)
            Dim bytes = File.ReadAllBytes(path)
            Dim tag = DeviceTag.Match(Encoding.Latin1.GetString(bytes))
            If tag.Success AndAlso Not result.ContainsKey(tag.Groups("type").Value) Then result.Add(tag.Groups("type").Value, (name, bytes))
        Next
        Return result
    End Function

    ' One preset file with the launcher's bindings and force feedback. Latin-1 keeps every byte of the rest as it was
    ' (UTF-8 tooltips included); only ASCII is inserted.
    Public Shared Function Rewrite(original As Byte(), bindings As IReadOnlyList(Of DrivingBinding), feedback As DrivingFeedback) As Byte()
        Dim text = Encoding.Latin1.GetString(original)
        Dim newline = If(text.Contains(vbCrLf), vbCrLf, vbLf)
        If bindings.Count > 0 Then
            If Not MapBlock.IsMatch(text) Then Throw New IOException("An F1 2020 preset has no action map to bind.")
            text = MapBlock.Replace(text, Function(map) RewriteMap(map, bindings, newline))
        End If
        If feedback IsNot Nothing Then text = RewriteFeedback(text, feedback, newline)
        Return Encoding.Latin1.GetBytes(text)
    End Function

    Private Shared Function RewriteMap(map As Match, bindings As IReadOnlyList(Of DrivingBinding), newline As String) As String
        Dim body = map.Groups("body").Value, closing = map.Groups("indent").Value
        ' Four spaces in from </ActionMap>, as F1 2020's files indent their actions; the same on every rewrite.
        Dim indent = closing & "    ", inner = closing & "        "
        Dim added As New StringBuilder()
        For Each binding In bindings
            For Each action In {binding.Action, Twin(binding.Action)}
                If action Is Nothing Then Continue For
                ' Every stock entry of the action goes, with its line.
                body = Regex.Replace(body, "[ \t]*<Action\s+actionName=""" & Regex.Escape(action) & """\s*(/>|>.*?</Action>)[ \t]*(\r?\n)?", "", RegexOptions.CultureInvariant Or RegexOptions.Singleline)
                added.Append(indent).Append("<Action actionName=""").Append(action).Append(""">").Append(newline)
                added.Append(inner).Append(AxisTag(binding)).Append(newline)
                added.Append(indent).Append("</Action>").Append(newline)
            Next
        Next
        If body.Length > 0 AndAlso Not body.EndsWith(vbLf, StringComparison.Ordinal) Then body &= newline
        Dim result = map.Groups("open").Value & body & added.ToString() & closing & "</ActionMap>"
        Check(result)
        Return result
    End Function

    Private Shared Function Twin(action As String) As String
        Dim value As String = Nothing
        Return If(DrivingControls.Twins.TryGetValue(action, value), value, Nothing)
    End Function

    ' F1 2020's input entry: <Axis axisName="di_x_axis" type="biDirectionalLower" deadZone="0.0" saturation="1.0" />.
    Public Shared Function AxisTag(binding As DrivingBinding) As String
        Return "<Axis axisName=""" & binding.Input & """ type=""" & binding.Calibration & """ deadZone=""" & Number(binding.DeadZone) & """ saturation=""" & Number(binding.Saturation) & """ />"
    End Function

    Private Shared Function Number(value As Decimal) As String
        Return value.ToString("0.0###", CultureInfo.InvariantCulture)
    End Function

    Private Shared Function RewriteFeedback(text As String, feedback As DrivingFeedback, newline As String) As String
        Dim values = {feedback.Strength.ToString(CultureInfo.InvariantCulture), feedback.OnTrack.ToString(CultureInfo.InvariantCulture), feedback.Rumblestrip.ToString(CultureInfo.InvariantCulture),
                      feedback.OffTrack.ToString(CultureInfo.InvariantCulture), feedback.WheelWeight.ToString(CultureInfo.InvariantCulture), If(feedback.UndersteerEnhance, "true", "false")}
        Dim block = FeedbackBlock.Match(text)
        If Not block.Success Then
            ' A preset without force feedback values (the Simucube files): one before its action maps.
            Dim maps = Regex.Match(text, "(?<indent>[ \t]*)<ActionMaps>", RegexOptions.CultureInvariant)
            If Not maps.Success Then Throw New IOException("An F1 2020 preset has no place for force feedback values.")
            Dim indent = maps.Groups("indent").Value
            Dim inserted As New StringBuilder()
            inserted.Append("<ForceFeedback>").Append(newline)
            For i = 0 To FeedbackElements.Length - 1
                inserted.Append(indent).Append("    <").Append(FeedbackElements(i)).Append(" value=""").Append(values(i)).Append(""" />").Append(newline)
            Next
            inserted.Append(indent).Append("</ForceFeedback>").Append(newline).Append(indent)
            Dim result = text.Substring(0, maps.Groups("indent").Index + indent.Length) & inserted.ToString() & text.Substring(maps.Groups("indent").Index + indent.Length)
            Check(FeedbackBlock.Match(result).Value)
            Return result
        End If
        Dim body = block.Groups("body").Value
        Dim closing = Regex.Match(body, "([ \t]*)\z", RegexOptions.CultureInvariant).Groups(1).Value
        Dim elementIndent = Regex.Match(body, "(?<=(^|\n))([ \t]*)<\w", RegexOptions.CultureInvariant).Groups(2).Value
        If elementIndent = "" Then elementIndent = closing & "    "
        For i = 0 To FeedbackElements.Length - 1
            Dim element = FeedbackElements(i)
            Dim pattern = If(element = "UnderstearEnhance", "Underst(?:ea|ee)rEnhance", element)
            Dim found = Regex.Match(body, "<(?<name>" & pattern & ")\s+value=""[^""]*""", RegexOptions.CultureInvariant)
            If found.Success Then
                body = body.Substring(0, found.Index) & "<" & found.Groups("name").Value & " value=""" & values(i) & """" & body.Substring(found.Index + found.Length)
            Else
                body = body.Substring(0, body.Length - closing.Length) & elementIndent & "<" & element & " value=""" & values(i) & """ />" & newline & closing
            End If
        Next
        Dim rewritten = "<ForceFeedback>" & body & "</ForceFeedback>"
        Check(rewritten)
        Return text.Substring(0, block.Index) & rewritten & text.Substring(block.Index + block.Length)
    End Function

    ' Every part the session writes is well-formed XML on its own, whatever the rest of the stock file is.
    Private Shared Sub Check(fragment As String)
        Try
            Dim document As New XmlDocument With {.XmlResolver = Nothing}
            Using reader = XmlReader.Create(New StringReader(fragment), New XmlReaderSettings With {.DtdProcessing = DtdProcessing.Prohibit, .XmlResolver = Nothing})
                document.Load(reader)
            End Using
        Catch ex As XmlException
            Throw New IOException("An F1 2020 preset could not be rewritten: " & ex.Message, ex)
        End Try
    End Sub

    ' The session's F12020VR_WHEELS: set when presets for DirectInput devices were written, removed otherwise.
    Public Shared Sub Configure(start As ProcessStartInfo, presets As SessionPresets)
        If presets IsNot Nothing AndAlso presets.Wheels <> "" Then start.Environment("F12020VR_WHEELS") = presets.Wheels Else start.Environment.Remove("F12020VR_WHEELS")
    End Sub

    ' session.txt's driving_controls line.
    Public Function Describe() As String
        If Files.Count = 0 AndAlso Unmatched.Count = 0 Then Return "none"
        Dim parts = Files.Select(Function(f) f.Name & " (" & f.Device & ": " & f.Actions.ToString(CultureInfo.InvariantCulture) & " actions" & If(f.Feedback, ", force feedback", "") & If(f.Added, ", added", "") & ")").ToList()
        If Unmatched.Count > 0 Then parts.Add("no F1 2020 preset: " & String.Join(", ", Unmatched))
        Return String.Join("; ", parts)
    End Function
End Class
