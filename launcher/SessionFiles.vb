Imports System.Text
Imports System.Xml

' Every game file a VR session changes is journaled before it changes and restored afterwards (AGENTS.md).
' The journal follows DIRT3VR's launcher/Recovery.vb (0bb2fdf) and the attribute-level graphics restore follows
' DiRT2VR's launcher/Transactions.vb GraphicsTransaction (05d3cf9); neither depends on the game. F1 2020 has two
' session files:
'   - <game>\d3d11.dll: absent before a session (another mod's d3d11.dll is refused), the package's proxy during it;
'   - Documents\My Games\F1 2020\hardwaresettings\hardware_settings_config.xml: the session's display attributes.
Public Class GraphicsChange
    Public Property Element As String = ""
    Public Property Attribute As String = ""
    ' Nothing when the attribute was absent before the session.
    Public Property Original As String
    Public Property Applied As String = ""
End Class

Public Class SessionJournal
    Public Property Schema As Integer = 1
    Public Property Id As String = Guid.NewGuid().ToString("N")
    Public Property GameRoot As String = ""
    Public Property CreatedUtc As DateTime = DateTime.UtcNow
    ' The proxy the session placed; recovery removes only a file with this hash.
    Public Property ProxyHash As String = ""
    Public Property GraphicsOriginalHash As String = ""
    Public Property GraphicsAppliedHash As String = ""
    Public Property GraphicsReadOnly As Boolean
    Public Property GraphicsChanges As New List(Of GraphicsChange)
End Class

' Recovery restored what it could; these files changed outside F12020VR and were left as they are.
Public Class RecoveryConflictException
    Inherits IOException
    Public ReadOnly Property Targets As IReadOnlyList(Of String)
    Public Sub New(message As String, conflicts As IReadOnlyList(Of String))
        MyBase.New(message)
        Targets = conflicts
    End Sub
End Class

' F1 2020's settings XML, read and written without changing anything but the edited attributes: whitespace,
' LF line ends, the BOM-less UTF-8 and the declaration line exactly as the game wrote it
' (<?xml version="1.0" encoding="UTF-8" ?>, which XmlWriter would respell) are kept.
Public NotInheritable Class GraphicsXml
    Public Const Root As String = "hardware_settings_config"

    Public Shared Function Read(bytes As Byte()) As XmlDocument
        Dim document As New XmlDocument With {.PreserveWhitespace = True, .XmlResolver = Nothing}
        Using input As New MemoryStream(bytes), reader = XmlReader.Create(input, New XmlReaderSettings With {.DtdProcessing = DtdProcessing.Prohibit, .XmlResolver = Nothing})
            document.Load(reader)
        End Using
        If document.DocumentElement Is Nothing OrElse document.DocumentElement.Name <> Root Then Throw New XmlException("Not F1 2020's hardware settings.")
        Return document
    End Function

    ' source: the bytes document was read from; their declaration line is written back unchanged. The document's
    ' own declaration node is removed, so use the document only for this.
    Public Shared Function Bytes(document As XmlDocument, source As Byte()) As Byte()
        If TypeOf document.FirstChild Is XmlDeclaration Then document.RemoveChild(document.FirstChild)
        Using output As New MemoryStream()
            Dim declaration = Text.Encoding.UTF8.GetBytes(DeclarationOf(source))
            output.Write(declaration, 0, declaration.Length)
            Using writer = XmlWriter.Create(output, New XmlWriterSettings With {.Encoding = New UTF8Encoding(False), .NewLineHandling = NewLineHandling.None, .Indent = False, .OmitXmlDeclaration = True})
                document.Save(writer)
            End Using
            Return output.ToArray()
        End Using
    End Function

    ' "<?xml … ?>" at the start of the file, or "" when it has none.
    Private Shared Function DeclarationOf(source As Byte()) As String
        Dim start = Text.Encoding.UTF8.GetString(source, 0, Math.Min(source.Length, 256))
        If Not start.StartsWith("<?xml", StringComparison.Ordinal) Then Return ""
        Dim [end] = start.IndexOf("?>", StringComparison.Ordinal)
        Return If([end] < 0, "", start.Substring(0, [end] + 2))
    End Function

    ' path: below the root, such as "graphics_card/resolution".
    Public Shared Function Find(document As XmlDocument, path As String) As XmlElement
        Return TryCast(document.SelectSingleNode("/" & Root & "/" & path), XmlElement)
    End Function
End Class

Public Class SessionFiles
    Private ReadOnly context As InstallContext
    Public ReadOnly Folder As String
    Public ReadOnly JournalPath As String
    Private ReadOnly graphicsBackup As String
    Private Const KeptRecords As Integer = 10

    Public Sub New(value As InstallContext)
        context = value
        Folder = Path.Combine(context.UserRoot, "recovery")
        JournalPath = Path.Combine(Folder, "pending.json")
        graphicsBackup = Path.Combine(Folder, "hardware_settings_config.original.xml")
    End Sub

    Public ReadOnly Property ProxyPath As String
        Get
            Return Path.Combine(context.GameRoot, "d3d11.dll")
        End Get
    End Property

    Public ReadOnly Property Pending As Boolean
        Get
            Return File.Exists(JournalPath)
        End Get
    End Property

    ' The display of a VR session: F1 2020 windowed at the chosen size, without VSync (the headset paces frames).
    ' displayMode 0 = windowed, 1 = fullscreen, 2 = windowed fullscreen (F1_2020.exe's telemetry formatter at 228353).
    Public Shared Function VrDisplay(width As Integer, height As Integer) As IReadOnlyList(Of GraphicsChange)
        Dim number = Function(value As Integer) value.ToString(Globalization.CultureInfo.InvariantCulture)
        Return {Change("graphics_card/resolution", "displayMode", "0"), Change("graphics_card/resolution", "width", number(width)),
                Change("graphics_card/resolution", "height", number(height)), Change("graphics_card/resolution", "vsync", "false")}
    End Function

    Private Shared Function Change(element As String, attribute As String, value As String) As GraphicsChange
        Return New GraphicsChange With {.Element = element, .Attribute = attribute, .Applied = value}
    End Function

    ' Another mod's d3d11.dll is never replaced. The package's own proxy can only be left by F12020VR itself
    ' (Setup never installs it), so a session journals it like an absent file and removes it afterwards.
    Public Sub RequireProxySlot(proxyHashes As IEnumerable(Of String))
        SafeFiles.NoLinks(ProxyPath)
        If File.Exists(ProxyPath) AndAlso Not proxyHashes.Contains(SafeFiles.Hash(ProxyPath)) Then
            Throw New IOException("Another d3d11.dll is in the F1 2020 folder (" & ProxyPath & "), probably from another mod. F12020VR will not replace it: remove that mod with its own instructions first. No files were changed.")
        End If
    End Sub

    ' Writes the journal and the original settings before changing anything; installProxy (the file worker) then
    ' copies the proxy. Each step is checked so that a failure leaves only what recovery can put back.
    Public Sub Prepare(proxyHash As String, proxyHashes As IEnumerable(Of String), changes As IReadOnlyList(Of GraphicsChange), installProxy As Action)
        context.RequireClosed()
        If Pending Then Throw New IOException("Files from an earlier session have not been restored yet. Choose Restore original files first.")
        RequireProxySlot(proxyHashes)
        SafeFiles.NoLinks(context.GraphicsPath)
        If Not File.Exists(context.GraphicsPath) Then Throw New IOException("Start F1 2020 normally once so that it creates its graphics settings, then launch VR again. No files were changed.")
        Dim original = File.ReadAllBytes(context.GraphicsPath)
        Dim document As XmlDocument
        Try
            document = GraphicsXml.Read(original)
        Catch ex As XmlException
            Throw New IOException("F1 2020's graphics settings could not be read (" & context.GraphicsPath & "): " & ex.Message & " Start F1 2020 normally once so that it writes them again. No files were changed.", ex)
        End Try
        Dim journal As New SessionJournal With {.GameRoot = context.GameRoot, .ProxyHash = proxyHash, .GraphicsReadOnly = SafeFiles.IsReadOnly(context.GraphicsPath), .GraphicsOriginalHash = SafeFiles.HashBytes(original)}
        For Each item In changes
            Dim node = GraphicsXml.Find(document, item.Element)
            If node Is Nothing Then Throw New IOException("F1 2020's graphics settings have no " & item.Element & " entry. Start F1 2020 normally once so that it writes them again. No files were changed.")
            journal.GraphicsChanges.Add(New GraphicsChange With {.Element = item.Element, .Attribute = item.Attribute, .Original = If(node.HasAttribute(item.Attribute), node.GetAttribute(item.Attribute), Nothing), .Applied = item.Applied})
            node.SetAttribute(item.Attribute, item.Applied)
        Next
        Dim modified = GraphicsXml.Bytes(document, original)
        journal.GraphicsAppliedHash = SafeFiles.HashBytes(modified)
        SafeFiles.NoLinks(Folder)
        Directory.CreateDirectory(Folder)
        SafeFiles.WriteAtomic(graphicsBackup, original)
        SafeFiles.SaveJson(JournalPath, journal)
        ' From here on, recovery owns both files.
        If SafeFiles.Hash(context.GraphicsPath) <> journal.GraphicsOriginalHash Then Throw New IOException("F1 2020's graphics settings changed while the session was being prepared.")
        SafeFiles.WriteAtomic(context.GraphicsPath, modified)
        installProxy()
        If Not File.Exists(ProxyPath) OrElse SafeFiles.Hash(ProxyPath) <> proxyHash Then Throw New IOException("The VR proxy could not be placed in the F1 2020 folder.")
    End Sub

    ' Puts back every file the journal names. removeProxy (the file worker) deletes the proxy, which is checked
    ' against the journal first. A file changed outside F12020VR is left as it is, and the journal is kept.
    Public Sub Recover(removeProxy As Action)
        context.RequireClosed()
        SafeFiles.NoLinks(Folder)
        If Not Pending Then Return
        Dim journal = SafeFiles.ReadJson(Of SessionJournal)(JournalPath)
        Dim id As Guid
        If journal.Schema <> 1 OrElse Not Guid.TryParseExact(journal.Id, "N", id) OrElse journal.GraphicsChanges Is Nothing OrElse journal.GraphicsChanges.Any(Function(c) c Is Nothing) Then
            Throw New IOException("The recovery journal is damaged; it and the backups were kept in " & Folder & ".")
        End If
        If Not String.Equals(journal.GameRoot, context.GameRoot, StringComparison.OrdinalIgnoreCase) Then Throw New IOException("The recovery journal belongs to another game folder (" & journal.GameRoot & "). It was kept.")
        Dim conflicts As New List(Of String)
        SafeFiles.NoLinks(ProxyPath)
        If File.Exists(ProxyPath) Then
            If SafeFiles.Hash(ProxyPath) = journal.ProxyHash Then removeProxy() Else conflicts.Add(ProxyPath)
        End If
        If journal.GraphicsOriginalHash <> "" Then
            SafeFiles.NoLinks(graphicsBackup) : SafeFiles.NoLinks(context.GraphicsPath)
            If Not File.Exists(graphicsBackup) OrElse SafeFiles.Hash(graphicsBackup) <> journal.GraphicsOriginalHash Then Throw New IOException("The backup of F1 2020's graphics settings is missing or changed (" & graphicsBackup & "). The journal was kept.")
            If Not File.Exists(context.GraphicsPath) Then
                SafeFiles.WriteAtomic(context.GraphicsPath, File.ReadAllBytes(graphicsBackup))
            Else
                Dim current = SafeFiles.Hash(context.GraphicsPath)
                If current = journal.GraphicsAppliedHash Then
                    SafeFiles.WriteAtomic(context.GraphicsPath, File.ReadAllBytes(graphicsBackup))
                ElseIf current <> journal.GraphicsOriginalHash Then
                    ' F1 2020 rewrites the file when it closes, and the player may change settings in the game: only the
                    ' attributes that still hold the session's value go back; everything else the game wrote stays.
                    Dim document As XmlDocument = Nothing
                    Dim written = File.ReadAllBytes(context.GraphicsPath)
                    Try
                        document = GraphicsXml.Read(written)
                    Catch ex As XmlException
                        conflicts.Add(context.GraphicsPath)
                    End Try
                    If document IsNot Nothing Then
                        For Each item In journal.GraphicsChanges
                            Dim node = GraphicsXml.Find(document, item.Element)
                            If node IsNot Nothing AndAlso node.HasAttribute(item.Attribute) AndAlso node.GetAttribute(item.Attribute) = item.Applied Then
                                If item.Original Is Nothing Then node.RemoveAttribute(item.Attribute) Else node.SetAttribute(item.Attribute, item.Original)
                            End If
                        Next
                        SafeFiles.WriteAtomic(context.GraphicsPath, GraphicsXml.Bytes(document, written))
                    End If
                End If
            End If
            If Not conflicts.Contains(context.GraphicsPath) Then SafeFiles.SetReadOnly(context.GraphicsPath, journal.GraphicsReadOnly)
        End If
        If conflicts.Count > 0 Then
            Throw New RecoveryConflictException("These files changed outside F12020VR during the session and were left as they are: " & String.Join(", ", conflicts) & ". Everything else was restored; the journal was kept in " & Folder & ".", conflicts)
        End If
        ' Restored: the journal and its backup stay as a record of the session (the last few only).
        File.Move(JournalPath, Path.Combine(Folder, journal.Id & "-restored.json"))
        If File.Exists(graphicsBackup) Then File.Move(graphicsBackup, Path.Combine(Folder, journal.Id & "-hardware_settings_config.original.xml"))
        Prune()
    End Sub

    Private Sub Prune()
        Try
            Dim records = New DirectoryInfo(Folder).GetFiles("*-restored.json").OrderByDescending(Function(f) f.LastWriteTimeUtc).Skip(KeptRecords).ToArray()
            For Each record In records
                Dim prefix = record.Name.Substring(0, record.Name.Length - "-restored.json".Length)
                For Each item In New DirectoryInfo(Folder).GetFiles(prefix & "-*")
                    item.Delete()
                Next
            Next
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' Old records are only kept for reference.
        End Try
    End Sub
End Class
