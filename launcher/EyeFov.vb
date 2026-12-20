Imports System.Globalization

' Matched eyes (LauncherSettings.MatchesEyes, docs/research/foveated-rendering.md): with TAA or DLSS in 3D both eyes
' render and submit the union of their horizontal fields of view, so the 3D scene is made that much wider to keep each
' eye's pixel density across. The eyes' fields of view are known only in a session: the renderer writes them
' (logs\<session>\eye-fov.txt, src/xr_runtime.cpp) and the next session with the same headset reads the newest.
Public NotInheritable Class EyeFov
    Public Const FileName As String = "eye-fov.txt"
    Private Const ReadLimit As Integer = 4096
    Private Const SearchLimit As Integer = 200
    ' A wider scene than this is refused as a bad reading (a Quest 3 needs 1.24, a Pimax-like canted display about 1.3).
    Public Const MaximumWidth As Double = 1.5

    ' How much wider the union of both eyes' horizontal extents is than the narrower-to-fill eye, from eye-fov.txt's
    ' "left=" and "right=" lines (radians: angleLeft angleRight angleUp angleDown); Nothing when unreadable. The 3D
    ' field-of-view crop scales both eyes' tangents alike, so the factor holds at every crop.
    Public Shared Function MatchedWidth(lines As IEnumerable(Of String)) As Double?
        Dim eyes As New Dictionary(Of String, Double())(StringComparer.Ordinal)
        For Each entry In lines
            Dim at = entry.IndexOf("="c)
            If at <= 0 Then Continue For
            Dim name = entry.Substring(0, at)
            If name <> "left" AndAlso name <> "right" Then Continue For
            Dim parts = entry.Substring(at + 1).Split(" "c, StringSplitOptions.RemoveEmptyEntries)
            If parts.Length <> 4 Then Return Nothing
            Dim values(3) As Double
            For i = 0 To 3
                If Not Double.TryParse(parts(i), NumberStyles.Float, CultureInfo.InvariantCulture, values(i)) OrElse Double.IsNaN(values(i)) OrElse Math.Abs(values(i)) >= 1.5 Then Return Nothing
            Next
            If values(0) >= values(1) Then Return Nothing
            eyes(name) = values
        Next
        If eyes.Count <> 2 Then Return Nothing
        Dim left = Math.Min(eyes("left")(0), eyes("right")(0)), right = Math.Max(eyes("left")(1), eyes("right")(1))
        Dim union = Math.Tan(right) - Math.Tan(left)
        Dim widest = 1.0
        For Each eye In eyes.Values
            widest = Math.Max(widest, union / (Math.Tan(eye(1)) - Math.Tan(eye(0))))
        Next
        If widest > MaximumWidth Then Return Nothing
        Return widest
    End Function

    ' The headset's name in a session.txt "headset=" line (before " · ").
    Public Shared Function HeadsetName(summary As String) As String
        If String.IsNullOrEmpty(summary) Then Return ""
        Dim at = summary.IndexOf(" · ", StringComparison.Ordinal)
        Return If(at > 0, summary.Substring(0, at), summary).Trim()
    End Function

    ' The newest session of this headset (HeadsetName) whose renderer wrote eye-fov.txt: its matched width and folder.
    Public Shared Function Load(context As InstallContext, headset As String) As (Width As Double, Folder As String)?
        If headset = "" Then Return Nothing
        Try
            Dim logs = Path.Combine(context.UserRoot, "logs")
            If Not Directory.Exists(logs) Then Return Nothing
            SafeFiles.NoLinks(logs)
            For Each folder In Directory.EnumerateDirectories(logs).OrderByDescending(Function(f) Path.GetFileName(f), StringComparer.Ordinal).Take(SearchLimit)
                Dim fov = Path.Combine(folder, FileName), info = Path.Combine(folder, "session.txt")
                If Not File.Exists(fov) OrElse Not File.Exists(info) Then Continue For
                SafeFiles.NoLinks(fov) : SafeFiles.NoLinks(info)
                If New FileInfo(fov).Length > ReadLimit OrElse New FileInfo(info).Length > 64 * 1024 Then Continue For
                Dim line = File.ReadLines(info).FirstOrDefault(Function(l) l.StartsWith("headset=", StringComparison.Ordinal))
                If line Is Nothing OrElse HeadsetName(line.Substring(8)) <> headset Then Continue For
                Dim width = MatchedWidth(File.ReadAllLines(fov))
                If width.HasValue Then Return (width.Value, folder)
            Next
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' Unreadable logs: the scene keeps the eye's own width.
        End Try
        Return Nothing
    End Function
End Class
