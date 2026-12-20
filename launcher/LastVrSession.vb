Imports System.Globalization

' The newest 3D session with a measured frame rate (logs\<yyyyMMdd-HHmmss>\performance-summary.json) and what it ran
' with (its session.txt): the 3D field of view and the Graphics > Performance toggles. The render scale and headset
' size come from the summary itself (the scale the session really used). DIRT3VR's LastVrSession, for F12020VR's logs.
Public NotInheritable Class LastVrSession
    Private Const ReadLimit As Integer = 64 * 1024
    Private Const SearchLimit As Integer = 200

    Public Property Started As DateTime
    Public Property Folder As String = ""
    Public Property Performance As MeasuredPerformance
    ' "WxH" percent, "100x100" for sessions before the 3D field of view existed.
    Public Property Fov As String = "100x100"
    Public Property LighterReflections As Boolean
    Public Property SharedOncePerPair As Boolean
    Public Property FrameGeneration As Boolean
    ' Anti-aliasing in 3D ("cmaa2" or "off"; "off" for sessions from before the choice, which had none).
    Public Property AntiAliasing As String = "off"
    ' DLSS's mode in that session ("" without DLSS, or from before the choice: Quality).
    Public Property DlssMode As String = ""
    ' A lab run (--stop-after): never the player's last session.
    Public Property Lab As Boolean
    ' Graphics > Quality as the session ran it (the game's settings with the VR choices over them); Nothing when the
    ' session did not record it (older builds) or it no longer reads.
    Public Property VrQuality As Dictionary(Of String, String)

    Public Shared Function FovKey(width As Integer, height As Integer) As String
        Return width.ToString(CultureInfo.InvariantCulture) & "x" & height.ToString(CultureInfo.InvariantCulture)
    End Function

    ' A session folder's session.txt lines ("key=value"); Nothing unless it was a 3D session.
    Public Shared Function Parse(lines As IEnumerable(Of String), started As DateTime, folder As String) As LastVrSession
        Dim values As New Dictionary(Of String, String)(StringComparer.Ordinal)
        For Each entry As String In lines
            Dim at = entry.IndexOf("="c)
            If at > 0 AndAlso Not values.ContainsKey(entry.Substring(0, at)) Then values(entry.Substring(0, at)) = entry.Substring(at + 1)
        Next
        Dim value As String = Nothing
        If Not values.TryGetValue("stereo", value) OrElse value <> "1" Then Return Nothing
        Dim result As New LastVrSession With {.Started = started, .Folder = folder,
            .LighterReflections = values.TryGetValue("lighter_reflections", value) AndAlso value = "1",
            .SharedOncePerPair = values.TryGetValue("shared_once_per_pair", value) AndAlso value = "1",
            .FrameGeneration = values.TryGetValue("frame_generation", value) AndAlso value = "2x",
            .Lab = values.TryGetValue("stop_after_s", value) AndAlso value <> ""}
        If values.TryGetValue("fov", value) AndAlso value <> "" Then result.Fov = value
        If values.TryGetValue("vr_antialiasing", value) AndAlso value <> "" Then result.AntiAliasing = value
        If result.AntiAliasing = "dlss" Then result.DlssMode = If(values.TryGetValue("dlss_mode", value) AndAlso value <> "", value, "quality")
        If values.TryGetValue("vr_quality", value) Then result.VrQuality = GraphicsCatalog.Current.ParseValues(value)
        Return result
    End Function

    ' The newest 3D session folder with a performance summary, lab runs left out, or Nothing.
    Public Shared Function Load(context As InstallContext) As LastVrSession
        Try
            Dim logs = Path.Combine(context.UserRoot, "logs")
            If Not Directory.Exists(logs) Then Return Nothing
            SafeFiles.NoLinks(logs)
            Dim folders = Directory.EnumerateDirectories(logs).
                Select(Function(folder) (Folder:=folder, Started:=StartedAt(Path.GetFileName(folder)))).
                Where(Function(item) item.Started.HasValue).OrderByDescending(Function(item) item.Started.Value).Take(SearchLimit)
            For Each item In folders
                Dim info = Path.Combine(item.Folder, "session.txt")
                If Not File.Exists(info) OrElse Not File.Exists(Path.Combine(item.Folder, MeasuredPerformance.FileName)) Then Continue For
                SafeFiles.NoLinks(info)
                If New FileInfo(info).Length > ReadLimit Then Continue For
                Dim result = Parse(File.ReadAllLines(info), item.Started.Value, item.Folder)
                If result Is Nothing OrElse result.Lab Then Continue For
                result.Performance = MeasuredPerformance.Load(item.Folder)
                If result.Performance IsNot Nothing Then Return result
            Next
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' Diagnostics only: unreadable logs simply show nothing.
        End Try
        Return Nothing
    End Function

    Private Shared Function StartedAt(name As String) As DateTime?
        Dim value As DateTime
        If DateTime.TryParseExact(name, "yyyyMMdd-HHmmss", CultureInfo.InvariantCulture, DateTimeStyles.None, value) Then Return value
        Return Nothing
    End Function

    ' "Last 3D session (2 Dec 16:31): 2576 × 2520 per eye at 100% · 85 FPS median, ... · limited by the GPU."
    Public Function Describe() As String
        Dim parts As New List(Of String)
        If Performance.HeadsetWidth > 0 AndAlso Performance.Scale > 0 Then
            parts.Add("headset " & Performance.HeadsetWidth & " × " & Performance.HeadsetHeight & " per eye at " & Performance.Scale & "%" &
                      If(Fov <> "100x100", ", field of view " & Fov.Replace("x", " × ") & "%", ""))
        End If
        parts.Add(Performance.Describe())
        Return "Last 3D session (" & Started.ToString("d MMM HH:mm", CultureInfo.CurrentCulture) & "): " & String.Join(" · ", parts) & "."
    End Function
End Class
