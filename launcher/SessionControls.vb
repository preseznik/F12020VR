' The Controls tab's part of one VR session (VrSession): a controller or wheel button that recenters. Its watcher
' (RecenterDeviceHost) runs in this session process from the game's start to its end and creates the request file the
' renderer takes (F12020VR_RECENTER_REQUEST_FILE, src/screen_settings.h RecenterPressed); the file sits in the
' session's log folder, so no game file changes. Lab runs can create one request at a set time (--lab-recenter-at),
' which checks the renderer's side without a button press.
Public NotInheritable Class SessionControls
    Implements IDisposable

    Public Const RequestFileName As String = "recenter.request"
    Private ReadOnly context As InstallContext
    Private ReadOnly binding As RecenterDeviceBinding
    Private ReadOnly labAt As TimeSpan?
    Private ReadOnly logFolder As String
    Private host As RecenterDeviceHost
    Private labDone As Boolean
    ' The request file, or "" when nothing recenters by button in this session.
    Public ReadOnly Property RequestPath As String

    Private Sub New(context As InstallContext, binding As RecenterDeviceBinding, logFolder As String, labAt As TimeSpan?)
        Me.context = context : Me.binding = binding : Me.logFolder = logFolder : Me.labAt = labAt
        RequestPath = If(binding IsNot Nothing OrElse labAt.HasValue, Path.Combine(logFolder, RequestFileName), "")
    End Sub

    Public Shared Function Plan(context As InstallContext, settings As LauncherSettings, logFolder As String, Optional labRecenterAt As TimeSpan? = Nothing) As SessionControls
        Return New SessionControls(context, settings.RecenterDevice, logFolder, labRecenterAt)
    End Function

    ' The game's environment, and the session.txt lines that record it.
    Public Sub Configure(start As ProcessStartInfo)
        If RequestPath <> "" Then
            If File.Exists(RequestPath) Then File.Delete(RequestPath)
            start.Environment("F12020VR_RECENTER_REQUEST_FILE") = RequestPath
        Else
            start.Environment.Remove("F12020VR_RECENTER_REQUEST_FILE")
        End If
        Dim wheel = "unreadable"
        Try
            wheel = SeatMenuWheel.Load(context).Count.ToString(Globalization.CultureInfo.InvariantCulture)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
        End Try
        Log("recenter_button=" & If(binding Is Nothing, "", binding.Describe()), "recenter_request=" & If(RequestPath = "", "", "1"),
            "lab_recenter_at_s=" & If(labAt.HasValue, CInt(labAt.Value.TotalSeconds).ToString(Globalization.CultureInfo.InvariantCulture), ""), "seat_menu_wheel_buttons=" & wheel)
    End Sub

    ' The game has started: watches the bound button while it runs.
    Public Sub Started(gameProcessId As Integer)
        If binding Is Nothing OrElse host IsNot Nothing Then Return
        host = New RecenterDeviceHost(DrivingInput.LibraryPath(context), binding, gameProcessId, RequestPath)
        If host.Failure <> "" Then Log("recenter_button_watch=failed " & host.Failure.Replace(Environment.NewLine, " "))
    End Sub

    ' Each poll of the session: a lab run's request once its time has come.
    Public Sub Tick(elapsed As TimeSpan)
        If labDone OrElse Not labAt.HasValue OrElse elapsed < labAt.Value Then Return
        labDone = True
        Try
            Using marker As New FileStream(RequestPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read)
            End Using
            Log("lab_recenter_request_utc=" & DateTime.UtcNow.ToString("o", Globalization.CultureInfo.InvariantCulture))
        Catch ex As IOException
            Log("lab_recenter_request=failed " & ex.Message)
        End Try
    End Sub

    ' Whether the renderer took the lab's request (the file is gone).
    Public ReadOnly Property LabRequestTaken As Boolean
        Get
            Return labDone AndAlso RequestPath <> "" AndAlso Not File.Exists(RequestPath)
        End Get
    End Property

    Private Sub Log(ParamArray lines As String())
        Try
            File.AppendAllLines(Path.Combine(logFolder, "session.txt"), lines)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' The session goes on; only its record lacks these lines.
        End Try
    End Sub

    ' The game has closed: the watcher stops (recenter-controller.json records it) and a leftover request goes.
    Public Sub Dispose() Implements IDisposable.Dispose
        host?.Dispose() : host = Nothing
        If labDone Then Log("lab_recenter_request_taken=" & If(LabRequestTaken, "1", "0"))
        Try
            If RequestPath <> "" AndAlso File.Exists(RequestPath) Then File.Delete(RequestPath)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
        End Try
    End Sub
End Class
