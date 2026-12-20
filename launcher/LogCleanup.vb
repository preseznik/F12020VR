Imports System.Text.RegularExpressions

' Removes old diagnostic data automatically, from DIRT3VR launcher/LogCleanup.vb (6aaa92b) with GRID Autosport VR's
' installer rule (launcher/DataCleanup.cs, 6a9df9c):
' - session log folders (logs\yyyyMMdd-HHmmss: session.txt, the native log, lab captures) older than 30 days; the
'   newest 20 always stay, whatever their age;
' - downloaded update installers (updates\<id>-F12020VR-<version>-Setup.exe) once this launcher is their version or
'   newer and, when the download left a receipt (Cleanup.vb), only while size and SHA-256 still match it (GRID2VR's
'   verified downloads, fa5a7ae), and unfinished downloads (.part) after a day.
' The window runs it when it opens and looks again every hour while it stays open (GRID2VR's DownloadCleanup.WhileOpen).
' Settings > Diagnostics > Clean up (Cleanup.vb) offers the rest at the player's choice.
' Recovery records are pruned by SessionFiles itself (the newest 10). It never runs while a VR session or F1 2020 runs or
' recovery is pending, never follows links, leaves anything it doesn't recognise or that is fresh or in use, runs at
' most once a day for at most a few seconds, and never blocks the launcher. logs\cleanup.json records what it removed.
Public NotInheritable Class LogCleanup
    Public Class Receipt
        Public Property Schema As Integer = 1
        Public Property CompletedUtc As DateTime
        Public Property SessionsRemoved As Integer
        Public Property InstallersRemoved As Integer
        Public Property FilesRemoved As Integer
        Public Property BytesRemoved As Long
        ' The session folders and installers removed, by name (the first MaxNames).
        Public Property Removed As New List(Of String)
        Public Property Skipped As String = ""
        Public Property Problems As New List(Of String)
    End Class

    Public Const KeepNewest As Integer = 20
    Public Shared ReadOnly MaximumAge As TimeSpan = TimeSpan.FromDays(30)
    Private Shared ReadOnly PartAge As TimeSpan = TimeSpan.FromDays(1)
    Private Shared ReadOnly Budget As TimeSpan = TimeSpan.FromSeconds(5)
    Private Const MaxNames As Integer = 200
    Private Shared ReadOnly SessionName As New Regex("\A[0-9]{8}-[0-9]{6}\z", RegexOptions.CultureInvariant)
    Private Shared ReadOnly InstallerName As New Regex("\A[0-9a-f]{32}-F12020VR-(?<version>[0-9A-Za-z.\-]+)-Setup\.exe(?<part>\.part)?\z", RegexOptions.CultureInvariant)

    ' Whether the launcher window runs it when it opens; the launcher tests turn it off and call Run themselves.
    Public Shared Property AtStartup As Boolean = True

    Private Sub New()
    End Sub

    Public Shared Function ReceiptPath(context As InstallContext) As String
        Return Path.Combine(context.UserRoot, "logs", "cleanup.json")
    End Function

    Public Shared Function RunAsync(context As InstallContext) As Task(Of Receipt)
        Return Task.Run(Function() Run(context, DateTime.UtcNow, BuildInfo.Version))
    End Function

    ' Why nothing may be removed now, or "".
    Public Shared Function Busy(context As InstallContext) As String
        If New SessionFiles(context).Pending Then Return "Recovery pending"
        If VrSession.Running() Then Return "A VR session is running"
        If InstallContext.GameRunning() Then Return "F1 2020 is running"
        Return ""
    End Function

    ' busyReason: why nothing may be removed now, or "" (Busy by default; the tests replace it).
    Public Shared Function Run(context As InstallContext, now As DateTime, currentVersion As String, Optional busyReason As Func(Of String) = Nothing) As Receipt
        Dim result As New Receipt
        Try
            Dim logs = Path.Combine(context.UserRoot, "logs")
            If Not Directory.Exists(logs) Then
                result.Skipped = "No logs yet"
                Return result
            End If
            Dim reason = If(busyReason Is Nothing, Busy(context), busyReason.Invoke())
            If reason <> "" Then
                result.Skipped = reason
                Return result
            End If
            Dim receiptFile = ReceiptPath(context)
            If CheckedRecently(receiptFile, now) Then
                result.Skipped = "Already checked today"
                Return result
            End If
            Dim watch = Stopwatch.StartNew()
            CleanSessions(logs, now - MaximumAge, result, watch)
            CleanInstallers(Path.Combine(context.UserRoot, "updates"), now, currentVersion, result, watch)
            result.CompletedUtc = now
            SafeFiles.SaveJson(receiptFile, result)
        Catch ex As Exception
            ' Locked or denied paths and odd files must never get in the way of playing.
            result.Skipped = "Cleanup deferred"
            Problem(result, ex)
        End Try
        Return result
    End Function

    Private Shared Function CheckedRecently(receiptFile As String, now As DateTime) As Boolean
        If Not File.Exists(receiptFile) Then Return False
        Try
            Dim previous = SafeFiles.ReadJson(Of Receipt)(receiptFile)
            Return previous IsNot Nothing AndAlso previous.CompletedUtc <= now AndAlso previous.CompletedUtc > now.AddDays(-1)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is System.Text.Json.JsonException
            Return False ' A damaged receipt is simply replaced.
        End Try
    End Function

    ' logs\yyyyMMdd-HHmmss folders hold one session each (VrSession.CreateLogFolder); the name orders them.
    Private Shared Sub CleanSessions(root As String, cutoff As DateTime, result As Receipt, watch As Stopwatch)
        SafeFiles.NoLinks(root)
        Dim entries = Directory.EnumerateDirectories(root).Take(20001).ToArray()
        If entries.Length > 20000 Then Return ' Keep the newest across the complete inventory only.
        Dim sessions = entries.Where(Function(folder) SessionName.IsMatch(Path.GetFileName(folder))).
            OrderByDescending(Function(folder) Path.GetFileName(folder), StringComparer.Ordinal).ToArray()
        For Each folder In sessions.Skip(KeepNewest)
            If watch.Elapsed > Budget Then Exit For
            Try
                If RemoveOldSession(folder, cutoff, result, watch) Then
                    result.SessionsRemoved += 1
                    Named(result, "logs\" & Path.GetFileName(folder))
                End If
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                Problem(result, ex)
            End Try
        Next
    End Sub

    ' True when the folder was removed: every file in it older than the cutoff, none in use, no links.
    Private Shared Function RemoveOldSession(folder As String, cutoff As DateTime, result As Receipt, watch As Stopwatch) As Boolean
        Dim files As New List(Of String), folders As New List(Of String), pendingFolders As New Stack(Of String)
        pendingFolders.Push(folder)
        ' Check the whole folder before deleting anything: links, fresh or locked files keep it.
        While pendingFolders.Count > 0
            Dim current = pendingFolders.Pop()
            SafeFiles.NoLinks(current)
            If Directory.GetLastWriteTimeUtc(current) >= cutoff Then Return False
            folders.Add(current)
            For Each entry In Directory.EnumerateFileSystemEntries(current)
                If files.Count + folders.Count > 25000 OrElse watch.Elapsed > Budget Then Return False
                SafeFiles.NoLinks(entry)
                If Directory.Exists(entry) Then
                    pendingFolders.Push(entry)
                Else
                    If File.GetLastWriteTimeUtc(entry) >= cutoff Then Return False
                    Using probe As New FileStream(entry, FileMode.Open, FileAccess.Read, FileShare.None)
                    End Using
                    files.Add(entry)
                End If
            Next
        End While
        ' A session-shaped name alone doesn't prove the folder is F12020VR's.
        Dim names = files.Where(Function(item) Path.GetDirectoryName(item) = folder).Select(Function(item) Path.GetFileName(item)).ToArray()
        If Not names.Any(Function(name) name = "session.txt" OrElse (name.StartsWith("native-", StringComparison.Ordinal) AndAlso name.EndsWith(".log", StringComparison.Ordinal))) Then Return False
        For Each item In files
            Dim size = New FileInfo(item).Length
            SafeFiles.SetReadOnly(item, False)
            File.Delete(item)
            result.FilesRemoved += 1 : result.BytesRemoved += size
        Next
        For Each emptied In folders.OrderByDescending(Function(entry) entry.Length)
            Directory.Delete(emptied)
        Next
        Return True
    End Function

    ' A new download already replaces the earlier ones (UpdateService.DownloadAsync); this removes the last one once it is
    ' installed, and a download that never finished.
    Private Shared Sub CleanInstallers(folder As String, now As DateTime, currentVersion As String, result As Receipt, watch As Stopwatch)
        If Not Directory.Exists(folder) Then Return
        SafeFiles.NoLinks(folder)
        Dim current As ReleaseVersion = Nothing
        Try
            current = ReleaseVersion.Parse(currentVersion)
        Catch ex As IOException
            ' A launcher without a release version keeps every finished download.
        End Try
        For Each item In Directory.EnumerateFiles(folder).Take(1000).Select(Function(name) New FileInfo(name)).ToArray()
            If watch.Elapsed > Budget Then Exit For
            Dim match = InstallerName.Match(item.Name)
            If Not match.Success Then Continue For
            Dim remove As Boolean
            If match.Groups("part").Success Then
                remove = item.LastWriteTimeUtc < now - PartAge
            ElseIf current IsNot Nothing Then
                Try
                    remove = ReleaseVersion.Parse(match.Groups("version").Value).CompareTo(current) <= 0
                Catch ex As IOException
                    remove = False
                End Try
            End If
            ' An installer that changed since it was downloaded (its receipt, Cleanup.vb) is not ours to judge.
            If Not remove OrElse (Not match.Groups("part").Success AndAlso Cleanup.InstallerProblem(item.FullName) IsNot Nothing) Then Continue For
            Try
                SafeFiles.NoLinks(item.FullName)
                Dim size = item.Length
                SafeFiles.SetReadOnly(item.FullName, False)
                item.Delete()
                result.InstallersRemoved += 1 : result.FilesRemoved += 1 : result.BytesRemoved += size
                Named(result, "updates\" & item.Name)
                Dim receipt = Cleanup.ReceiptFor(item.FullName)
                If Not match.Groups("part").Success AndAlso File.Exists(receipt) Then
                    SafeFiles.NoLinks(receipt)
                    result.BytesRemoved += New FileInfo(receipt).Length
                    File.Delete(receipt)
                End If
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                Problem(result, ex) ' Still running, or held by antivirus: next time.
            End Try
        Next
    End Sub

    Private Shared Sub Named(result As Receipt, name As String)
        If result.Removed.Count < MaxNames Then result.Removed.Add(name)
    End Sub

    Private Shared Sub Problem(result As Receipt, ex As Exception)
        If result.Problems.Count < 20 Then result.Problems.Add(ex.Message)
    End Sub
End Class
