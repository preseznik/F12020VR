' The Controls tab's part of one VR session (VrSession): a controller or wheel button that recenters, and one that
' toggles VR. Their watcher (RecenterDeviceHost) runs in this session process from the game's start to its end and
' creates the request files the renderer takes (F12020VR_RECENTER_REQUEST_FILE and F12020VR_TOGGLE_REQUEST_FILE,
' src/screen_settings.h RecenterRequested and ToggleRequested); the files sit in the session's log folder, so no game
' file changes. Lab runs can create one request of each at a set time (--lab-recenter-at, --lab-toggle-vr-at), which
' checks the renderer's side without a button press.
Public NotInheritable Class SessionControls
    Implements IDisposable

    Public Const RequestFileName As String = "recenter.request"
    Public Const ToggleRequestFileName As String = "toggle-vr.request"
    Private ReadOnly context As InstallContext
    Private ReadOnly binding As RecenterDeviceBinding
    Private ReadOnly toggleBinding As RecenterDeviceBinding
    Private ReadOnly logFolder As String
    Private ReadOnly labRecenter As LabRequest
    Private ReadOnly labToggle As LabRequest
    Private host As RecenterDeviceHost
    ' The request file, or "" when nothing recenters by button in this session.
    Public ReadOnly Property RequestPath As String
    ' The Toggle VR request file, or "" when nothing toggles VR by button in this session.
    Public ReadOnly Property ToggleRequestPath As String

    ' A lab run's one request at a set time; session.txt names it (lab_<name>_...).
    Private NotInheritable Class LabRequest
        Public ReadOnly At As TimeSpan?
        Public ReadOnly Name As String
        Public RequestPath As String = ""
        Public Done As Boolean

        Public Sub New(at As TimeSpan?, name As String)
            Me.At = at : Me.Name = name
        End Sub

        Public ReadOnly Property Taken As Boolean
            Get
                Return Done AndAlso RequestPath <> "" AndAlso Not File.Exists(RequestPath)
            End Get
        End Property
    End Class

    Private Sub New(context As InstallContext, settings As LauncherSettings, logFolder As String, labRecenterAt As TimeSpan?, labToggleAt As TimeSpan?)
        Me.context = context : Me.binding = settings.RecenterDevice : Me.toggleBinding = settings.ToggleVrDevice : Me.logFolder = logFolder
        labRecenter = New LabRequest(labRecenterAt, "recenter")
        labToggle = New LabRequest(labToggleAt, "toggle_vr")
        RequestPath = If(binding IsNot Nothing OrElse labRecenterAt.HasValue, Path.Combine(logFolder, RequestFileName), "")
        ToggleRequestPath = If(toggleBinding IsNot Nothing OrElse labToggleAt.HasValue, Path.Combine(logFolder, ToggleRequestFileName), "")
        labRecenter.RequestPath = RequestPath : labToggle.RequestPath = ToggleRequestPath
    End Sub

    Public Shared Function Plan(context As InstallContext, settings As LauncherSettings, logFolder As String, Optional labRecenterAt As TimeSpan? = Nothing,
                                Optional labToggleVrAt As TimeSpan? = Nothing) As SessionControls
        Return New SessionControls(context, settings, logFolder, labRecenterAt, labToggleVrAt)
    End Function

    ' The game's environment, and the session.txt lines that record it.
    Public Sub Configure(start As ProcessStartInfo)
        For Each item In {(RequestPath, "F12020VR_RECENTER_REQUEST_FILE"), (ToggleRequestPath, "F12020VR_TOGGLE_REQUEST_FILE")}
            If item.Item1 <> "" Then
                If File.Exists(item.Item1) Then File.Delete(item.Item1)
                start.Environment(item.Item2) = item.Item1
            Else
                start.Environment.Remove(item.Item2)
            End If
        Next
        Dim wheel = "unreadable"
        Try
            wheel = SeatMenuWheel.Load(context).Count.ToString(Globalization.CultureInfo.InvariantCulture)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
        End Try
        Dim seconds = Function(at As TimeSpan?) If(at.HasValue, CInt(at.Value.TotalSeconds).ToString(Globalization.CultureInfo.InvariantCulture), "")
        Log("recenter_button=" & If(binding Is Nothing, "", binding.Describe()), "recenter_request=" & If(RequestPath = "", "", "1"),
            "lab_recenter_at_s=" & seconds(labRecenter.At), "seat_menu_wheel_buttons=" & wheel,
            "toggle_vr_button=" & If(toggleBinding Is Nothing, "", toggleBinding.Describe()), "toggle_vr_request=" & If(ToggleRequestPath = "", "", "1"),
            "lab_toggle_vr_at_s=" & seconds(labToggle.At))
    End Sub

    ' The game has started: watches the bound buttons while it runs.
    Public Sub Started(gameProcessId As Integer)
        If host IsNot Nothing Then Return
        Dim watches As New List(Of RecenterDeviceHost.Watch)
        If binding IsNot Nothing Then watches.Add(New RecenterDeviceHost.Watch With {.Binding = binding, .RequestPath = RequestPath, .LogName = "recenter-controller.json"})
        If toggleBinding IsNot Nothing Then watches.Add(New RecenterDeviceHost.Watch With {.Binding = toggleBinding, .RequestPath = ToggleRequestPath, .LogName = "toggle-vr-controller.json"})
        If watches.Count = 0 Then Return
        host = New RecenterDeviceHost(DrivingInput.LibraryPath(context), watches, gameProcessId)
        If host.Failure <> "" Then Log("controller_button_watch=failed " & host.Failure.Replace(Environment.NewLine, " "))
    End Sub

    ' Each poll of the session: a lab run's requests once their time has come.
    Public Sub Tick(elapsed As TimeSpan)
        For Each lab In {labRecenter, labToggle}
            If lab.Done OrElse Not lab.At.HasValue OrElse elapsed < lab.At.Value Then Continue For
            lab.Done = True
            Try
                Using marker As New FileStream(lab.RequestPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read)
                End Using
                Log("lab_" & lab.Name & "_request_utc=" & DateTime.UtcNow.ToString("o", Globalization.CultureInfo.InvariantCulture))
            Catch ex As IOException
                Log("lab_" & lab.Name & "_request=failed " & ex.Message)
            End Try
        Next
    End Sub

    ' Whether the renderer took the lab's recenter request (the file is gone).
    Public ReadOnly Property LabRequestTaken As Boolean
        Get
            Return labRecenter.Taken
        End Get
    End Property

    ' Whether the renderer took the lab's Toggle VR request.
    Public ReadOnly Property LabToggleTaken As Boolean
        Get
            Return labToggle.Taken
        End Get
    End Property

    Private Sub Log(ParamArray lines As String())
        Try
            File.AppendAllLines(Path.Combine(logFolder, "session.txt"), lines)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' The session goes on; only its record lacks these lines.
        End Try
    End Sub

    ' The game has closed: the watchers stop (recenter-controller.json and toggle-vr-controller.json record them) and
    ' leftover requests go.
    Public Sub Dispose() Implements IDisposable.Dispose
        host?.Dispose() : host = Nothing
        For Each lab In {labRecenter, labToggle}
            If lab.Done Then Log("lab_" & lab.Name & "_request_taken=" & If(lab.Taken, "1", "0"))
        Next
        For Each request In {RequestPath, ToggleRequestPath}
            Try
                If request <> "" AndAlso File.Exists(request) Then File.Delete(request)
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            End Try
        Next
    End Sub
End Class
