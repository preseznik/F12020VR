Imports System.Globalization
Imports System.Runtime.InteropServices
Imports System.Text.RegularExpressions

' Settings > Diagnostics > Clean up, from DiRT1VR launcher/Core/Cleanup.cs (6ba789a, itself after GRID2VR's cleanup of
' verified downloads and old sessions, fa5a7ae): what F12020VR itself left behind and no longer needs, listed first
' (Plan), then moved to the Recycle Bin (Run) for the entries the player ticked. Only files F12020VR made qualify, each
' checked again just before it moves:
' - downloaded installers of this version or older (updates\<id>-F12020VR-<version>-Setup.exe; when the download left a
'   receipt, size and SHA-256 must still match it) and unfinished downloads;
' - session log folders (logs\yyyyMMdd-HHmmss with session.txt or a native log) older than the newest five, never the
'   running session's;
' - the logs and downloads of another F1 2020 folder F12020VR was used with that no longer has F1 2020 in it (its
'   recovery records name it);
' - in the game folder, with no session running and nothing to restore: a dxgi.dll or d3d11.dll byte-identical to this
'   package's proxy (it stops the next desktop launch), and the presets and benchmark file a session adds
'   (actionmaps\f12020vr_*.xml, benchmark\f12020vr_lab.xml) when F12020VR's own header is still in them.
' Never: F1 2020's saves, settings or other game files, the player's F12020VR settings, profiles, seat, driving controls
' or recovery records, or anything another program made. LogCleanup.vb keeps removing old logs on its own; this is the
' player's choice of the rest, also for the uninstaller (--cleanup-uninstall: all session logs and downloads).
Public Enum CleanupKind
    Installer
    Download
    SessionLogs
    Proxy
    Preset
End Enum

Public NotInheritable Class CleanupItem
    Public ReadOnly Property Kind As CleanupKind
    Public ReadOnly Property Path As String
    Public ReadOnly Property Bytes As Long
    Public ReadOnly Property What As String
    Public ReadOnly Property Ticked As Boolean

    Public Sub New(kind As CleanupKind, path As String, bytes As Long, what As String, ticked As Boolean)
        Me.Kind = kind : Me.Path = path : Me.Bytes = bytes : Me.What = what : Me.Ticked = ticked
    End Sub

    Public ReadOnly Property Size As String
        Get
            Return Cleanup.FormatBytes(Bytes)
        End Get
    End Property
End Class

Public NotInheritable Class CleanupPlan
    Public ReadOnly Property Items As New List(Of CleanupItem)
    Public ReadOnly Property Notes As New List(Of String)
End Class

Public NotInheritable Class CleanupResult
    Public Property Moved As Integer
    Public Property Bytes As Long
    Public ReadOnly Property Problems As New List(Of String)
End Class

Public NotInheritable Class Cleanup
    Public Const KeepSessions As Integer = 5
    Private Shared ReadOnly PartAge As TimeSpan = TimeSpan.FromHours(1)
    Private Shared ReadOnly SessionName As New Regex("\A[0-9]{8}-[0-9]{6}\z", RegexOptions.CultureInvariant)
    Public Shared ReadOnly InstallerName As New Regex("\A[0-9a-f]{32}-F12020VR-(?<version>[0-9A-Za-z.\-]+)-Setup\.exe(?<part>\.part)?\z", RegexOptions.CultureInvariant)
    Private Shared ReadOnly DataFolderName As New Regex("\A[0-9A-F]{24}\z", RegexOptions.CultureInvariant)
    Private Shared ReadOnly AddedPreset As New Regex("\Af12020vr_[0-9a-f]{8}\.xml\z", RegexOptions.CultureInvariant)
    ' The first line of every preset a session adds (SessionPresets.AddedPreset).
    Private Const AddedHeader As String = "<!-- Added by F12020VR for one session"

    Private Sub New()
    End Sub

    ' The receipt a download leaves beside its installer: "<sha256> <size>".
    Public Shared Function ReceiptFor(installer As String) As String
        Return installer & ".sha256"
    End Function

    Public Shared Sub WriteReceipt(installer As String, sha256 As String, size As Long)
        SafeFiles.WriteAtomic(ReceiptFor(installer), Text.Encoding.ASCII.GetBytes(sha256.ToLowerInvariant() & " " & size.ToString(CultureInfo.InvariantCulture)))
    End Sub

    ' Nothing when the installer is as it was downloaded (or an older launcher left no receipt), else why not.
    Public Shared Function InstallerProblem(installer As String) As String
        Dim receipt = ReceiptFor(installer)
        If Not File.Exists(receipt) Then Return Nothing
        Try
            SafeFiles.NoLinks(receipt)
            Dim parts = File.ReadAllText(receipt).Trim().Split(" "c)
            Dim size As Long
            If parts.Length <> 2 OrElse Not Long.TryParse(parts(1), NumberStyles.None, CultureInfo.InvariantCulture, size) Then Return "unreadable receipt"
            If New FileInfo(installer).Length <> size Then Return "size changed"
            Return If(String.Equals(SafeFiles.Hash(installer), parts(0), StringComparison.OrdinalIgnoreCase), Nothing, "contents changed")
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            Return ex.Message
        End Try
    End Function

    ' everything: for the uninstaller, every session log folder (not only those past the newest five), and only this game
    ' folder's data.
    Public Shared Function Plan(context As InstallContext, Optional everything As Boolean = False) As CleanupPlan
        Dim result As New CleanupPlan
        Dim running = RunningLogFolder(context)
        Downloads(context.UserRoot, "", result.Items)
        SessionLogs(context.UserRoot, "", everything, running, result.Items)
        If Not everything Then
            GameFolder(context, result)
            OtherFolders(context, result)
        End If
        Return result
    End Function

    Private Shared Function Plain(entry As FileSystemInfo) As Boolean
        Return Not entry.Attributes.HasFlag(FileAttributes.ReparsePoint)
    End Function

    Private Shared Function CurrentVersion() As ReleaseVersion
        Try
            Return ReleaseVersion.Parse(BuildInfo.Version)
        Catch ex As IOException
            Return Nothing ' A launcher without a release version keeps every finished download.
        End Try
    End Function

    Private Shared Sub Downloads(root As String, elsewhere As String, items As List(Of CleanupItem))
        Dim folder As New DirectoryInfo(Path.Combine(root, "updates"))
        If Not folder.Exists OrElse Not Plain(folder) Then Return
        Dim current = CurrentVersion()
        For Each file In folder.EnumerateFiles().Take(1000).ToArray()
            Dim match = InstallerName.Match(file.Name)
            If Not Plain(file) OrElse Not match.Success Then Continue For
            If match.Groups("part").Success Then
                If DateTime.UtcNow - file.LastWriteTimeUtc > PartAge Then items.Add(New CleanupItem(CleanupKind.Download, file.FullName, file.Length, "An unfinished update download" & elsewhere, True))
                Continue For
            End If
            Dim version As ReleaseVersion = Nothing
            Try
                version = ReleaseVersion.Parse(match.Groups("version").Value)
            Catch ex As IOException
                Continue For
            End Try
            If current Is Nothing OrElse version.CompareTo(current) > 0 Then Continue For
            If InstallerProblem(file.FullName) IsNot Nothing Then Continue For ' changed since it was downloaded: not ours to judge
            Dim receipt = New FileInfo(ReceiptFor(file.FullName))
            items.Add(New CleanupItem(CleanupKind.Installer, file.FullName, file.Length + If(receipt.Exists, receipt.Length, 0),
                                      "The installer of F12020VR " & match.Groups("version").Value & ", already installed or older" & If(receipt.Exists, " (checked against its download)", "") & elsewhere, True))
        Next
    End Sub

    ' The running VR session's log folder (session.json), or "".
    Private Shared Function RunningLogFolder(context As InstallContext) As String
        If Not VrSession.Running() Then Return ""
        Dim status = SessionStatus.Read(SessionStatus.PathFor(context))
        Return If(status Is Nothing OrElse String.IsNullOrEmpty(status.LogFolder), "", Path.GetFullPath(status.LogFolder))
    End Function

    Private Shared Sub SessionLogs(root As String, elsewhere As String, everything As Boolean, running As String, items As List(Of CleanupItem))
        Dim logs As New DirectoryInfo(Path.Combine(root, "logs"))
        If Not logs.Exists OrElse Not Plain(logs) Then Return
        Dim sessions = logs.EnumerateDirectories().Take(20001).Where(Function(d) SessionName.IsMatch(d.Name)).
            OrderByDescending(Function(d) d.Name, StringComparer.Ordinal).ToList()
        For i = 0 To sessions.Count - 1
            Dim folder = sessions(i)
            If i < KeepSessions AndAlso Not everything Then Continue For
            If running <> "" AndAlso String.Equals(folder.FullName, running, StringComparison.OrdinalIgnoreCase) Then Continue For
            If Not Ours(folder) Then Continue For
            Dim bytes = FolderBytes(folder)
            If Not bytes.HasValue Then Continue For ' a link inside: left alone
            items.Add(New CleanupItem(CleanupKind.SessionLogs, folder.FullName, bytes.Value, "Logs of the session of " & Started(folder.Name) & elsewhere, True))
        Next
    End Sub

    ' A session-shaped name alone doesn't prove the folder is F12020VR's (as LogCleanup).
    Private Shared Function Ours(folder As DirectoryInfo) As Boolean
        Return folder.EnumerateFiles().Any(Function(f) f.Name = "session.txt" OrElse (f.Name.StartsWith("native-", StringComparison.Ordinal) AndAlso f.Name.EndsWith(".log", StringComparison.Ordinal)))
    End Function

    Private Shared Function Started(name As String) As String
        Return DateTime.ParseExact(name, "yyyyMMdd-HHmmss", CultureInfo.InvariantCulture).ToString("d MMM yyyy HH:mm", CultureInfo.InvariantCulture)
    End Function

    ' The size of a folder's files; Nothing when it holds a link (junction, symbolic link) anywhere.
    Private Shared Function FolderBytes(folder As DirectoryInfo) As Long?
        If Not Plain(folder) Then Return Nothing
        Dim total As Long
        Dim count = 0
        For Each entry In folder.EnumerateFileSystemInfos("*", New EnumerationOptions With {.RecurseSubdirectories = True, .AttributesToSkip = 0, .IgnoreInaccessible = False})
            count += 1
            If Not Plain(entry) OrElse count > 25000 Then Return Nothing
            Dim file = TryCast(entry, FileInfo)
            If file IsNot Nothing Then total += file.Length
        Next
        Return total
    End Function

    Private Shared Sub GameFolder(context As InstallContext, plan As CleanupPlan)
        If Not Directory.Exists(context.GameRoot) Then Return
        If New SessionFiles(context).Pending Then
            plan.Notes.Add("A VR session's files have not been restored yet: choose Restore original files first. Clean up leaves the game folder alone until then.")
            Return
        End If
        If VrSession.Running() OrElse InstallContext.GameRunning() Then
            plan.Notes.Add("F1 2020 or a VR session is running: Clean up leaves the game folder alone until it closes.")
            Return
        End If
        Dim shipped As HashSet(Of String)
        Try
            shipped = Package.ProxyHashes(context)
        Catch ex As IOException
            shipped = New HashSet(Of String)() ' no package manifest (a damaged install): no proxy is recognised
        End Try
        For Each name In SessionFiles.ProxyNames
            Dim proxy As New FileInfo(Path.Combine(context.GameRoot, name))
            If Not proxy.Exists OrElse Not Plain(proxy) Then Continue For
            If shipped.Contains(SafeFiles.Hash(proxy.FullName)) Then
                plan.Items.Add(New CleanupItem(CleanupKind.Proxy, proxy.FullName, proxy.Length, "F12020VR's " & name & " left in the game folder without a session (it stops the next desktop launch)", True))
            ElseIf name = SessionFiles.Dx12Proxy Then
                plan.Notes.Add(proxy.FullName & " is not this version's F12020VR proxy: Clean up leaves it. If another mod put it there, move it out before Launch VR.")
            End If
        Next
        Dim presets As New DirectoryInfo(Path.Combine(context.GameRoot, "actionmaps"))
        If presets.Exists AndAlso Plain(presets) Then
            For Each file In presets.EnumerateFiles("f12020vr_*.xml").Take(100).ToArray()
                If Plain(file) AndAlso AddedPreset.IsMatch(file.Name) AndAlso Added(file) Then
                    plan.Items.Add(New CleanupItem(CleanupKind.Preset, file.FullName, file.Length, "A controller preset a session added, left in F1 2020's actionmaps folder", True))
                End If
            Next
        End If
        Dim lab As New FileInfo(Path.Combine(context.GameRoot, "benchmark", SessionFiles.LabFileName))
        If lab.Exists AndAlso Plain(lab) Then plan.Items.Add(New CleanupItem(CleanupKind.Preset, lab.FullName, lab.Length, "A lab session's race start file, left in F1 2020's benchmark folder", True))
    End Sub

    Private Shared Function Added(file As FileInfo) As Boolean
        If file.Length > SessionPresets.MaxFileBytes Then Return False
        Try
            Using reader As New StreamReader(file.FullName, Text.Encoding.Latin1)
                Dim first = reader.ReadLine()
                Return first IsNot Nothing AndAlso first.StartsWith(AddedHeader, StringComparison.Ordinal)
            End Using
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            Return False
        End Try
    End Function

    ' The data of other F1 2020 folders F12020VR was used with (%LOCALAPPDATA%\F12020VR\<id>): when its recovery records
    ' name a game folder that no longer has F1 2020, its logs and downloads go too. Settings and records stay.
    Private Shared Sub OtherFolders(context As InstallContext, plan As CleanupPlan)
        Dim parent = Path.GetDirectoryName(context.UserRoot)
        If parent Is Nothing OrElse Not Directory.Exists(parent) OrElse Not Plain(New DirectoryInfo(parent)) Then Return
        For Each folder In New DirectoryInfo(parent).EnumerateDirectories().Take(1000).ToArray()
            If Not DataFolderName.IsMatch(folder.Name) OrElse folder.Name = context.Id OrElse Not Plain(folder) Then Continue For
            Dim game = RecordedGame(folder, parent)
            If game = "" OrElse File.Exists(Path.Combine(game, InstallContext.Dx12ExecutableName)) Then Continue For
            Dim elsewhere = " (" & game & ", which no longer has F1 2020)"
            If File.Exists(Path.Combine(folder.FullName, "recovery", "pending.json")) Then
                plan.Notes.Add("A VR session in " & game & " did not finish, and that folder no longer has F1 2020. Its recovery records stay in " & Path.Combine(folder.FullName, "recovery") & ".")
            End If
            Downloads(folder.FullName, elsewhere, plan.Items)
            SessionLogs(folder.FullName, elsewhere, True, "", plan.Items)
        Next
    End Sub

    ' The game folder a data folder's recovery records name, when its id is that folder's; "" if none does.
    Private Shared Function RecordedGame(folder As DirectoryInfo, parent As String) As String
        Dim recovery As New DirectoryInfo(Path.Combine(folder.FullName, "recovery"))
        If Not recovery.Exists OrElse Not Plain(recovery) Then Return ""
        For Each record In recovery.EnumerateFiles("*.json").Where(Function(f) f.Name = "pending.json" OrElse f.Name.EndsWith("-restored.json", StringComparison.Ordinal)).Take(20).ToArray()
            Try
                If Not Plain(record) OrElse record.Length > 1048576 Then Continue For
                Dim journal = SafeFiles.ReadJson(Of SessionJournal)(record.FullName)
                If journal Is Nothing OrElse String.IsNullOrWhiteSpace(journal.GameRoot) OrElse Not Path.IsPathFullyQualified(journal.GameRoot) Then Continue For
                If New InstallContext(journal.GameRoot, parent).Id = folder.Name Then Return journal.GameRoot
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is Text.Json.JsonException OrElse TypeOf ex Is ArgumentException
            End Try
        Next
        Return ""
    End Function

    ' Moves the chosen entries to the Recycle Bin. Each must still be in a fresh plan (same kind, place and size), so
    ' nothing that changed since it was shown is touched; F1 2020 and a VR session must not be running.
    Public Shared Function Run(context As InstallContext, chosen As IEnumerable(Of CleanupItem), Optional everything As Boolean = False) As CleanupResult
        Dim result As New CleanupResult
        If InstallContext.GameRunning() OrElse VrSession.Running() Then
            result.Problems.Add("Close F1 2020 first: nothing was moved.")
            Return result
        End If
        Dim fresh As New Dictionary(Of String, CleanupItem)(StringComparer.OrdinalIgnoreCase)
        For Each item In Plan(context, everything).Items
            fresh(item.Path) = item
        Next
        For Each item In chosen
            Dim now As CleanupItem = Nothing
            If Not fresh.TryGetValue(item.Path, now) OrElse now.Kind <> item.Kind OrElse now.Bytes <> item.Bytes Then
                result.Problems.Add(item.Path & " changed since it was listed, so it was left in place.")
                Continue For
            End If
            Dim paths As New List(Of String) From {item.Path}
            If item.Kind = CleanupKind.Installer AndAlso File.Exists(ReceiptFor(item.Path)) Then paths.Add(ReceiptFor(item.Path))
            Dim problem = Recycle.Invoke(paths)
            If problem IsNot Nothing Then
                result.Problems.Add(item.Path & ": " & problem)
                Continue For
            End If
            result.Moved += 1 : result.Bytes += item.Bytes
        Next
        Return result
    End Function

    ' Moves files and folders to the Recycle Bin: Nothing when done, else why not. Tests replace it.
    Public Shared Property Recycle As Func(Of IReadOnlyList(Of String), String) = AddressOf RecycleBin

    ' The shell's delete with undo. If something would be deleted for good instead (too large for the bin, a drive
    ' without one), Windows asks first.
    Private Shared Function RecycleBin(paths As IReadOnlyList(Of String)) As String
        Dim operation As New ShFileOperation With {
            .Func = 3, ' FO_DELETE
            .From = String.Join(ChrW(0), paths) & ChrW(0) & ChrW(0),
            .Flags = &H40 Or &H10 Or &H4 Or &H400 Or &H4000} ' ALLOWUNDO, NOCONFIRMATION, SILENT, NOERRORUI, WANTNUKEWARNING
        Dim code = SHFileOperationW(operation)
        If code <> 0 Then Return "could not be moved to the Recycle Bin (error " & code.ToString("x", CultureInfo.InvariantCulture) & ")"
        If operation.Aborted Then Return "left in place (cancelled)"
        Return If(paths.Any(Function(p) Path.Exists(p)), "left in place", Nothing)
    End Function

    Public Shared Function FormatBytes(bytes As Long) As String
        If bytes >= (1L << 30) Then Return (bytes / CDbl(1L << 30)).ToString("0.0", CultureInfo.CurrentCulture) & " GB"
        If bytes >= (1L << 20) Then Return (bytes / CDbl(1L << 20)).ToString("0.0", CultureInfo.CurrentCulture) & " MB"
        If bytes >= 1024 Then Return (bytes / 1024.0).ToString("0", CultureInfo.CurrentCulture) & " KB"
        Return bytes.ToString(CultureInfo.CurrentCulture) & " bytes"
    End Function

    ' What the dialog's total says for the ticked entries.
    Public Shared Function Total(items As IEnumerable(Of CleanupItem)) As String
        Dim chosen = items.ToList()
        Return If(chosen.Count = 0, "Nothing ticked.", chosen.Count.ToString(CultureInfo.CurrentCulture) & " ticked, " & FormatBytes(chosen.Sum(Function(i) i.Bytes)) & ".")
    End Function

    ' --cleanup-plan / --cleanup-run: one line per entry ("x Kind Bytes Path | What"), notes, and for a run what moved.
    Public Shared Function Report(plan As CleanupPlan, result As CleanupResult) As List(Of String)
        Dim lines = plan.Items.Select(Function(i) If(i.Ticked, "x", " ") & " " & i.Kind.ToString() & " " & i.Bytes.ToString(CultureInfo.InvariantCulture) & " " & i.Path & " | " & i.What).
            Concat(plan.Notes.Select(Function(n) "note: " & n)).ToList()
        If result IsNot Nothing Then
            lines.Add("moved " & result.Moved.ToString(CultureInfo.InvariantCulture) & " " & result.Bytes.ToString(CultureInfo.InvariantCulture))
            lines.AddRange(result.Problems.Select(Function(p) "problem: " & p))
        End If
        Return lines
    End Function

    <StructLayout(LayoutKind.Sequential, CharSet:=CharSet.Unicode)>
    Private Structure ShFileOperation
        Public Window As IntPtr
        Public Func As UInteger
        <MarshalAs(UnmanagedType.LPWStr)> Public From As String
        <MarshalAs(UnmanagedType.LPWStr)> Public [To] As String
        Public Flags As UShort
        <MarshalAs(UnmanagedType.Bool)> Public Aborted As Boolean
        Public NameMappings As IntPtr
        <MarshalAs(UnmanagedType.LPWStr)> Public Title As String
    End Structure

    <DllImport("shell32.dll", CharSet:=CharSet.Unicode)>
    Private Shared Function SHFileOperationW(ByRef operation As ShFileOperation) As Integer
    End Function
End Class
