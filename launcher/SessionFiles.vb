Imports System.Text
Imports System.Xml

' Every game file a VR session changes is journaled before it changes and restored afterwards (AGENTS.md).
' The journal follows DIRT3VR's launcher/Recovery.vb (0bb2fdf) and the attribute-level graphics restore follows
' DiRT2VR's launcher/Transactions.vb GraphicsTransaction (05d3cf9); neither depends on the game. F1 2020 has two
' session files:
'   - <game>\d3d11.dll: absent before a session (another mod's d3d11.dll is refused), the package's proxy during it;
'   - Documents\My Games\F1 2020\hardwaresettings\hardware_settings_config.xml: the session's display attributes;
'   - <game>\actionmaps\<device>.xml: the device presets with the launcher's driving controls (SessionPresets.vb), and
'     f12020vr_<pidvid>.xml added for a DirectInput device F1 2020 has no preset for (deleted on restore).
Public Class GraphicsChange
    Public Property Element As String = ""
    Public Property Attribute As String = ""
    ' Nothing when the attribute was absent before the session.
    Public Property Original As String
    Public Property Applied As String = ""
    ' Left as it is during the session, but its original always comes back: the game writes it because of the session
    ' (the window position of a windowed session), never because the player changed it.
    Public Property Keep As Boolean
End Class

Public Class SessionJournal
    Public Property Schema As Integer = 1
    Public Property Id As String = Guid.NewGuid().ToString("N")
    Public Property GameRoot As String = ""
    Public Property CreatedUtc As DateTime = DateTime.UtcNow
    ' The proxy the session placed; recovery removes only a file with this hash. Its file name: dxgi.dll for the DX12
    ' executable (VR since 2026-12-01), d3d11.dll for the DX11 one (research sessions, and journals written before).
    Public Property ProxyHash As String = ""
    Public Property ProxyName As String = "d3d11.dll"
    Public Property GraphicsOriginalHash As String = ""
    Public Property GraphicsAppliedHash As String = ""
    Public Property GraphicsReadOnly As Boolean
    Public Property GraphicsChanges As New List(Of GraphicsChange)
    ' Lab sessions only: the benchmark file the session created in the game's benchmark folder (absent before).
    Public Property LabFileHash As String = ""
    ' The device presets the session rewrote with the launcher's driving controls (journals before them have none).
    Public Property Presets As New List(Of PresetChange)
End Class

Public Class PresetChange
    ' The file name in <game>\actionmaps.
    Public Property Name As String = ""
    Public Property OriginalHash As String = ""
    Public Property AppliedHash As String = ""
    ' Added by the session (no original, no backup): restore deletes it while it still holds the session's version.
    Public Property Added As Boolean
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

    ' The proxies a session can place: the DX12 executable imports dxgi.dll, the DX11 one loads d3d11.dll.
    Public Shared ReadOnly ProxyNames As String() = {"dxgi.dll", "d3d11.dll"}
    Public Const Dx12Proxy As String = "dxgi.dll"

    Public Function ProxyPathFor(name As String) As String
        If Not ProxyNames.Contains(name) Then Throw New IOException("Unknown proxy file name.")
        Return Path.Combine(context.GameRoot, name)
    End Function

    ' The DX12 proxy, the one Launch VR places.
    Public ReadOnly Property ProxyPath As String
        Get
            Return ProxyPathFor(Dx12Proxy)
        End Get
    End Property

    Public ReadOnly Property Pending As Boolean
        Get
            Return File.Exists(JournalPath)
        End Get
    End Property

    ' F1 2020 reads -benchmark files from <game>\benchmark only ("benchmark/%s" in F1_2020.exe), so a lab session that
    ' drives straight into a race places one there for its length.
    Public Const LabFileName As String = "f12020vr_lab.xml"
    Public ReadOnly Property LabFilePath As String
        Get
            Return Path.Combine(context.GameRoot, "benchmark", LabFileName)
        End Get
    End Property

    ' The benchmark's camera_mode values F1 2020 accepts (RVA df79d0 compares the attribute, ignoring case, with the names
    ' at 214a8d8; anything else is Cycle, which changes the onboard camera every 10 s). The example file's own names
    ' (cockpit, chase, ...) are F1 2018's and fall back to Cycle (docs/research/benchmark.md).
    Public Shared Function BenchmarkCameraMode(camera As String) As String
        Select Case camera
            Case "cockpit" : Return "ForceCockpit"
            Case "chase" : Return "ForceChase"
            Case "chase_far" : Return "ForceChaseFar"
            Case "nose" : Return "ForceBonnet"
            Case "pod" : Return "ForcePod"
            Case "replay" : Return "Replay"
            Case Else : Return "Cycle"
        End Select
    End Function

    ' A benchmark start (the lab's, and the direct start's): one track, the chosen onboard camera, the driver whose car is
    ' followed (and, with the direct start, driven) and their grid slot; looping until the session closes the game, or
    ' once. hardwareSettings: whether the file names hardware_settings_config.xml for the benchmark to load (the example
    ' does). docs/research/benchmark.md, direct-start.md.
    Public Shared Function LabBenchmark(camera As String, track As String, weather As String, cars As Integer, laps As Integer, Optional hardwareSettings As Boolean = True,
                                        Optional driver As String = "sebastian_vettel", Optional gridSlot As Integer = 10, Optional repeat As Boolean = True) As Byte()
        Dim text = String.Format(Globalization.CultureInfo.InvariantCulture,
            "<?xml version=""1.0"" standalone=""yes"" ?>" & vbLf &
            "<!-- F12020VR session (removed when the session ends) -->" & vbLf &
            "<config infinite_loop=""{7}""" & If(hardwareSettings, " hardware_settings=""hardware_settings_config.xml""", "") & " show_fps=""false"" >" & vbLf &
            "  <track name=""{0}"" laps=""{1}"" weather=""{2}"" num_cars=""{3}"" camera_mode=""{4}"" driver=""{5}"" grid_pos=""{6}"" />" & vbLf &
            "</config>" & vbLf, track, laps, weather, cars, BenchmarkCameraMode(camera), driver, gridSlot, If(repeat, "true", "false"))
        Return New UTF8Encoding(False).GetBytes(text)
    End Function

    ' The display of a VR session: F1 2020 windowed at the chosen size, without VSync (the headset paces frames).
    ' displayMode 0 = windowed, 1 = fullscreen, 2 = windowed fullscreen (F1_2020.exe's telemetry formatter at 228353).
    ' quality: Graphics > Quality's choices (GraphicsCatalog); effective: what the session runs with (the game's settings with
    ' those over them), to keep Lighter reflections from raising a lighter car reflections choice.
    ' antiAliasing: LauncherSettings.VrAntiAliasing for 3D ("cmaa2", "taa", "dlss" or "off"; "" leaves CMAA2 as the game
    ' has it). TAA and DLSS need matched eyes (the session's F12020VR_MATCHED_EYES).
    Public Shared Function VrDisplay(width As Integer, height As Integer, Optional stereo As Boolean = False, Optional lighterReflections As Boolean = False,
                                     Optional quality As IDictionary(Of String, String) = Nothing, Optional effective As IDictionary(Of String, String) = Nothing,
                                     Optional antiAliasing As String = "") As IReadOnlyList(Of GraphicsChange)
        Dim number = Function(value As Integer) value.ToString(Globalization.CultureInfo.InvariantCulture)
        ' In priority order: the VR quality first, so that Lighter reflections and what 3D and the window need win on an
        ' attribute both set (Merge).
        Dim changes As New List(Of GraphicsChange)
        If quality IsNot Nothing Then changes.AddRange(GraphicsCatalog.Current.Changes(quality))
        changes.AddRange({Change("graphics_card/resolution", "displayMode", "0"), Change("graphics_card/resolution", "width", number(width)),
                Change("graphics_card/resolution", "height", number(height)), Change("graphics_card/resolution", "vsync", "false"),
                New GraphicsChange With {.Element = "graphics_card/resolution/windowPosition", .Attribute = "x", .Keep = True},
                New GraphicsChange With {.Element = "graphics_card/resolution/windowPosition", .Attribute = "y", .Keep = True}})
        If stereo Then
            ' One eye per game frame: checkerboard rendering and motion blur carry the previous frame (the other eye's), and
            ' dynamic resolution would change each eye's sharpness (ProJict 56032356). TAA and DLSS only as chosen, with
            ' matched eyes: DLSS alone (the lab's DLSS Quality, docs/research/foveated-rendering.md), TAA alone.
            changes.AddRange({Change("antialiasing", "taa", If(antiAliasing = "taa", "true", "false")), Change("antialiasing", "dlss", If(antiAliasing = "dlss", "true", "false")),
                              Change("antialiasing", "checkerboard", "false"),
                              Change("postprocess", "motionBlur", "false"), Change("dynamicresolution_enabled", "value", "false")})
            ' FidelityFX sharpening (cas) sharpens TAA's output: without TAA both eyes are black (lap 20261202-231505).
            changes.Add(Change("antialiasing", "cas", "0"))
            ' CMAA2 smooths edges within each frame, so it never mixes the eyes (about 3 % of the frame rate); off with TAA
            ' and DLSS, which smooth edges themselves.
            If antiAliasing <> "" Then changes.Add(Change("antialiasing", "cmaa2", If(antiAliasing = "cmaa2", "true", "false")))
            If lighterReflections Then
                ' Graphics > Performance: the game's own cheaper modes (F1_2020_dx12.exe 128ecb0 / 128efe0 parse them). The
                ' reflection cube renders one face per frame at half resolution instead of six at double, the environment
                ' map alternates frames, and the mirrors drop their high-detail, crowd and particles.
                ' Car reflections at Medium or below already have no cube and a smaller map: Lighter leaves them.
                Dim car As String = Nothing
                If effective Is Nothing OrElse Not effective.TryGetValue("CarReflections", car) OrElse Not {"ultralow", "low", "medium"}.Contains(car) Then
                    changes.AddRange({Change("vehicle_reflections", "cubeMapUpdateMode", "oneFacePerFrame"), Change("vehicle_reflections", "cubeMapScale", "1.0"),
                                      Change("vehicle_reflections", "envMapUpdateMode", "alternate"), Change("vehicle_reflections", "envMapScale", "1.0")})
                End If
                changes.AddRange({Change("mirrors", "highDetailMirrors", "false"), Change("mirrors", "crowdInMirrors", "false"),
                                  Change("mirrors", "particlesInMirrors", "false")})
            End If
            ' Both mirrors every frame: with the game's "alternate" (one mirror a frame) and one eye a frame, a mirror shows
            ' another mirror's picture in some frames and flickers between the eyes (ProJict 56032356; 18 % fewer frames
            ' at VR Ultra on an RTX 4080 SUPER, docs/research/each-eye.md). Over the quality and Lighter reflections.
            changes.Add(Change("mirrors", "mirrorsUpdateMode", "both"))
        End If
        Return Merge(changes)
    End Function

    ' One change per attribute: a later change of the same element and attribute replaces an earlier one in place, so the
    ' journal records each attribute's original exactly once.
    Public Shared Function Merge(changes As IEnumerable(Of GraphicsChange)) As IReadOnlyList(Of GraphicsChange)
        Dim result As New List(Of GraphicsChange)
        Dim index As New Dictionary(Of String, Integer)(StringComparer.Ordinal)
        For Each item In changes
            Dim key = item.Element & "@" & item.Attribute
            Dim at As Integer
            If index.TryGetValue(key, at) Then
                result(at) = item
            Else
                index(key) = result.Count : result.Add(item)
            End If
        Next
        Return result
    End Function

    Public Shared Function Change(element As String, attribute As String, value As String) As GraphicsChange
        Return New GraphicsChange With {.Element = element, .Attribute = attribute, .Applied = value}
    End Function

    ' Another mod's dxgi.dll or d3d11.dll (ReShade, for one) is never replaced. The package's own proxy can only be
    ' left by F12020VR itself (Setup never installs it), so a session journals it like an absent file and removes it.
    Public Sub RequireProxySlot(proxyHashes As IEnumerable(Of String), Optional proxyName As String = Dx12Proxy)
        Dim target = ProxyPathFor(proxyName)
        SafeFiles.NoLinks(target)
        If File.Exists(target) AndAlso Not proxyHashes.Contains(SafeFiles.Hash(target)) Then
            Throw New IOException("Another " & proxyName & " is in the F1 2020 folder (" & target & "), probably from another mod. F12020VR will not replace it: remove that mod with its own instructions first. No files were changed.")
        End If
    End Sub

    ' Writes the journal and the original settings before changing anything; installProxy (the file worker) then
    ' copies the proxy. Each step is checked so that a failure leaves only what recovery can put back.
    Public Sub Prepare(proxyHash As String, proxyHashes As IEnumerable(Of String), changes As IReadOnlyList(Of GraphicsChange), installProxy As Action,
                       Optional labFile As Byte() = Nothing, Optional proxyName As String = Dx12Proxy, Optional presets As SessionPresets = Nothing)
        context.RequireClosed()
        If Pending Then Throw New IOException("Files from an earlier session have not been restored yet. Choose Restore original files first.")
        RequireProxySlot(proxyHashes, proxyName)
        Dim presetFiles = If(presets Is Nothing, New List(Of SessionPresets.PresetFile)(), presets.Files)
        For Each item In presetFiles
            Dim target = PresetPath(item.Name)
            SafeFiles.NoLinks(target)
            If item.Added Then
                If File.Exists(target) Then Throw New IOException("F1 2020's actionmaps folder already holds " & item.Name & ", the preset F12020VR adds for " & item.Device & " during a session. Remove it, then launch again. No files were changed.")
            ElseIf Not File.Exists(target) OrElse SafeFiles.Hash(target) <> SafeFiles.HashBytes(item.Original) Then
                Throw New IOException("F1 2020's " & item.Name & " changed while the session was being prepared. No files were changed.")
            End If
        Next
        If labFile IsNot Nothing Then
            SafeFiles.NoLinks(LabFilePath)
            If File.Exists(LabFilePath) Then Throw New IOException("A lab benchmark file is already in the game folder (" & LabFilePath & "). Remove it first. No files were changed.")
            If Not Directory.Exists(Path.GetDirectoryName(LabFilePath)) Then Throw New IOException("F1 2020's benchmark folder is missing. Verify the game files in Steam. No files were changed.")
        End If
        SafeFiles.NoLinks(context.GraphicsPath)
        If Not File.Exists(context.GraphicsPath) Then Throw New IOException("Start F1 2020 normally once so that it creates its graphics settings, then launch VR again. No files were changed.")
        Dim original = File.ReadAllBytes(context.GraphicsPath)
        Dim document As XmlDocument
        Try
            document = GraphicsXml.Read(original)
        Catch ex As XmlException
            Throw New IOException("F1 2020's graphics settings could not be read (" & context.GraphicsPath & "): " & ex.Message & " Start F1 2020 normally once so that it writes them again. No files were changed.", ex)
        End Try
        Dim journal As New SessionJournal With {.GameRoot = context.GameRoot, .ProxyHash = proxyHash, .ProxyName = proxyName, .GraphicsReadOnly = SafeFiles.IsReadOnly(context.GraphicsPath), .GraphicsOriginalHash = SafeFiles.HashBytes(original),
                                                .LabFileHash = If(labFile Is Nothing, "", SafeFiles.HashBytes(labFile))}
        For Each item In presetFiles
            journal.Presets.Add(New PresetChange With {.Name = item.Name, .OriginalHash = If(item.Added, "", SafeFiles.HashBytes(item.Original)), .AppliedHash = SafeFiles.HashBytes(item.Applied), .Added = item.Added})
        Next
        For Each item In changes
            Dim node = GraphicsXml.Find(document, item.Element)
            If node Is Nothing AndAlso item.Keep Then Continue For ' Nothing to restore.
            If node Is Nothing Then Throw New IOException("F1 2020's graphics settings have no " & item.Element & " entry. Start F1 2020 normally once so that it writes them again. No files were changed.")
            Dim before = If(node.HasAttribute(item.Attribute), node.GetAttribute(item.Attribute), Nothing)
            journal.GraphicsChanges.Add(New GraphicsChange With {.Element = item.Element, .Attribute = item.Attribute, .Original = before, .Applied = If(item.Keep, If(before, ""), item.Applied), .Keep = item.Keep})
            If Not item.Keep Then node.SetAttribute(item.Attribute, item.Applied)
        Next
        Dim modified = GraphicsXml.Bytes(document, original)
        journal.GraphicsAppliedHash = SafeFiles.HashBytes(modified)
        SafeFiles.NoLinks(Folder)
        Directory.CreateDirectory(Folder)
        SafeFiles.WriteAtomic(graphicsBackup, original)
        For Each item In presetFiles.Where(Function(f) Not f.Added)
            SafeFiles.WriteAtomic(PresetBackup(item.Name), item.Original)
        Next
        SafeFiles.SaveJson(JournalPath, journal)
        ' From here on, recovery owns both files.
        If SafeFiles.Hash(context.GraphicsPath) <> journal.GraphicsOriginalHash Then Throw New IOException("F1 2020's graphics settings changed while the session was being prepared.")
        SafeFiles.WriteAtomic(context.GraphicsPath, modified)
        If labFile IsNot Nothing Then SafeFiles.WriteAtomic(LabFilePath, labFile)
        For Each item In presetFiles
            Try
                SafeFiles.WriteAtomic(PresetPath(item.Name), item.Applied)
            Catch ex As UnauthorizedAccessException
                Throw New IOException("F12020VR can't write F1 2020's actionmaps folder (" & Path.GetDirectoryName(PresetPath(item.Name)) & "), so the driving controls can't be applied. Turn them off under Controls > Driving, or give your user write access to the F1 2020 folder.", ex)
            End Try
        Next
        ' An empty proxyHash: a lab session without the proxy (the stock DX12 executable never loads it).
        If proxyHash = "" Then Return
        installProxy()
        Dim placed = ProxyPathFor(proxyName)
        If Not File.Exists(placed) OrElse SafeFiles.Hash(placed) <> proxyHash Then Throw New IOException("The VR proxy could not be placed in the F1 2020 folder.")
    End Sub

    ' A device preset in the game's actionmaps folder, by its file name only.
    Public Function PresetPath(name As String) As String
        If String.IsNullOrEmpty(name) OrElse Not System.Text.RegularExpressions.Regex.IsMatch(name, "\A[A-Za-z0-9_\-.]{1,96}\.xml\z") Then Throw New IOException("The recovery journal names an unexpected preset file.")
        Return Path.Combine(context.GameRoot, "actionmaps", name)
    End Function

    Private Function PresetBackup(name As String) As String
        PresetPath(name)
        Return Path.Combine(Folder, "preset-" & name)
    End Function

    ' Puts back every file the journal names. removeProxy (the file worker) deletes the proxy, which is checked
    ' against the journal first. A file changed outside F12020VR is left as it is, and the journal is kept.
    Public Sub Recover(removeProxy As Action)
        context.RequireClosed()
        SafeFiles.NoLinks(Folder)
        If Not Pending Then Return
        Dim journal = SafeFiles.ReadJson(Of SessionJournal)(JournalPath)
        Dim id As Guid
        If journal.Schema <> 1 OrElse Not Guid.TryParseExact(journal.Id, "N", id) OrElse journal.GraphicsChanges Is Nothing OrElse journal.GraphicsChanges.Any(Function(c) c Is Nothing) OrElse
           journal.Presets Is Nothing OrElse journal.Presets.Any(Function(p) p Is Nothing) Then
            Throw New IOException("The recovery journal is damaged; it and the backups were kept in " & Folder & ".")
        End If
        If Not String.Equals(journal.GameRoot, context.GameRoot, StringComparison.OrdinalIgnoreCase) Then Throw New IOException("The recovery journal belongs to another game folder (" & journal.GameRoot & "). It was kept.")
        Dim conflicts As New List(Of String)
        If Not ProxyNames.Contains(If(journal.ProxyName, "")) Then Throw New IOException("The recovery journal names an unknown proxy; it was kept in " & Folder & ".")
        Dim placed = ProxyPathFor(journal.ProxyName)
        SafeFiles.NoLinks(placed)
        If File.Exists(placed) AndAlso journal.ProxyHash <> "" Then
            If SafeFiles.Hash(placed) = journal.ProxyHash Then removeProxy() Else conflicts.Add(placed)
        End If
        If journal.LabFileHash <> "" Then
            SafeFiles.NoLinks(LabFilePath)
            If File.Exists(LabFilePath) Then
                If SafeFiles.Hash(LabFilePath) = journal.LabFileHash Then File.Delete(LabFilePath) Else conflicts.Add(LabFilePath)
            End If
        End If
        ' The device presets: a file that still holds the session's version gets its original back, or goes when the
        ' session added it.
        For Each item In journal.Presets
            Dim target = PresetPath(item.Name), backup = PresetBackup(item.Name)
            SafeFiles.NoLinks(target) : SafeFiles.NoLinks(backup)
            Dim current = If(File.Exists(target), SafeFiles.Hash(target), "")
            If item.Added Then
                If current = "" Then Continue For
                If current = item.AppliedHash Then File.Delete(target) Else conflicts.Add(target)
                Continue For
            End If
            If current = item.OriginalHash Then Continue For
            If current <> "" AndAlso current <> item.AppliedHash Then conflicts.Add(target) : Continue For
            If Not File.Exists(backup) OrElse SafeFiles.Hash(backup) <> item.OriginalHash Then Throw New IOException("The backup of F1 2020's " & item.Name & " is missing or changed (" & backup & "). The journal was kept.")
            SafeFiles.WriteAtomic(target, File.ReadAllBytes(backup))
        Next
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
                            If node IsNot Nothing AndAlso (item.Keep OrElse (node.HasAttribute(item.Attribute) AndAlso node.GetAttribute(item.Attribute) = item.Applied)) Then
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
        For Each item In journal.Presets
            Dim backup = PresetBackup(item.Name)
            If File.Exists(backup) Then File.Move(backup, Path.Combine(Folder, journal.Id & "-preset-" & item.Name), True)
        Next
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
