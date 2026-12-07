Imports System.Diagnostics

' Launcher > End session and Stop VR while a session runs, from the window or its notification-area icon (BackgroundHost),
' as DIRT3VR does (launcher/InteractiveSession.vb StopVr and StopAsync, 6aaa92b). F12020VR's session runs in its own
' process (F12020VR.exe --launch), so the window finds it through the session's status (SessionStatus).
' Stop VR creates the request file the renderer polls (F12020VR_XR_STOP_FILE, src/screen_vr12.cpp): the headset session
' ends and F1 2020 goes on on the monitor until it closes. End session asks F1 2020 to close as its window's close button
' would, as a lab run's time limit does; the session process restores the original files once it has closed.
Public Module SessionRequests
    Public Const StopVrFileName As String = "xr-stop.request"
    Public Const StopVrVariable As String = "F12020VR_XR_STOP_FILE"

    ' The running session's status, or Nothing when none runs or the status belongs to a session that ended.
    Public Function Running(status As SessionStatus) As Boolean
        Return status IsNot Nothing AndAlso status.State <> "Ready" AndAlso status.State <> "Failed"
    End Function

    ' Nothing without a running VR session (none, Launch on the monitor, a research session), True while the headset shows
    ' the game, False after Stop VR.
    Public Function VrState(status As SessionStatus) As Boolean?
        If Not Running(status) OrElse String.IsNullOrEmpty(status.StopVrPath) Then Return Nothing
        Return Not File.Exists(status.StopVrPath)
    End Function

    ' Whether End session can ask F1 2020 to close: its window exists.
    Public Function CanEnd(status As SessionStatus) As Boolean
        Return Running(status) AndAlso status.GameWindowReady
    End Function

    Public Function StopVr(status As SessionStatus) As String
        Dim vr = VrState(status)
        If Not vr.HasValue Then Return "No VR session is running."
        If Not vr.Value Then Return VrStoppedMessage
        If Not Path.IsPathFullyQualified(status.StopVrPath) OrElse Not String.Equals(Path.GetFileName(status.StopVrPath), StopVrFileName, StringComparison.OrdinalIgnoreCase) Then
            Throw New IOException("The session's Stop VR request is not where F12020VR puts it. Close F1 2020 to end the session.")
        End If
        SafeFiles.NoLinks(status.StopVrPath)
        Try
            Using stream As New FileStream(status.StopVrPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read)
                stream.Write(Text.Encoding.UTF8.GetBytes("launcher-requested stop" & vbLf))
            End Using
        Catch ex As IOException When File.Exists(status.StopVrPath)
            ' Already requested.
        End Try
        Return VrStoppedMessage
    End Function

    Public Const VrStoppedMessage As String = "VR stopped: F1 2020 goes on on the monitor, still with the VR graphics settings. Its original files come back when it closes; End session closes it."

    ' Asks every F1 2020 process to close (one runs: the session holds the game's files). Returns what the window shows.
    Public Function EndSession(status As SessionStatus, Optional closeWindow As Func(Of Process, Boolean) = Nothing) As String
        If Not CanEnd(status) Then Return "F1 2020 is still starting. End session works once its window is open."
        Dim close = If(closeWindow, Function(game As Process) game.CloseMainWindow())
        Dim asked = False
        For Each game In Process.GetProcessesByName("F1_2020").Concat(Process.GetProcessesByName("F1_2020_dx12"))
            Using game
                Try
                    asked = close(game) OrElse asked
                Catch ex As Exception When TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is ComponentModel.Win32Exception
                    ' Already closing.
                End Try
            End Using
        Next
        Return If(asked, "Closing F1 2020… Its original files come back as soon as it has closed.",
                  "F1 2020 didn't take the request to close. Close it from its own menu; its original files come back when it closes.")
    End Function
End Module
