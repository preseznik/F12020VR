Imports System.Drawing
Imports System.Runtime.InteropServices
Imports System.Windows.Forms

' From DiRT2VR launcher/LaunchProgress.vb (05d3cf9): the window starts the session process and follows its
' session.json until the game window is ready or the session ends. A running session process alone does not
' mean that the game window exists.
Public Class LaunchProgressState
    Private ReadOnly processId As Integer
    Private ReadOnly requestedUtc As DateTime
    Public Property Message As String = "Starting the VR session…"
    Public Property Finished As Boolean
    Public Property WindowReady As Boolean
    Public Property EndedWithoutStatus As Boolean
    Public Property Status As SessionStatus

    Public Sub New(processId As Integer, requestedUtc As DateTime)
        Me.processId = processId : Me.requestedUtc = requestedUtc
    End Sub

    Public Sub Observe(current As SessionStatus, exited As Boolean)
        If Finished Then Return
        If current IsNot Nothing AndAlso current.ProcessId = processId AndAlso current.UpdatedUtc >= requestedUtc Then
            Status = current
            If Not String.IsNullOrWhiteSpace(current.StartupMessage) Then Message = current.StartupMessage
            If current.State = "Ready" OrElse current.State = "Failed" Then
                Message = current.Message : Finished = True : Return
            End If
            If current.GameWindowReady Then
                WindowReady = True : Finished = True : Return
            End If
        End If
        If exited Then
            EndedWithoutStatus = True : Finished = True
            Message = "The VR session stopped without a report. Open logs for details, then choose Restore original files if F12020VR asks for it."
        End If
    End Sub
End Class

Public Class LaunchProgressForm
    Inherits LauncherForm
    Private ReadOnly stage As New Label With {.Name = "StartupMessage", .AutoSize = True, .Dock = DockStyle.Fill, .MaximumSize = New Size(380, 0)}
    Private ReadOnly elapsed As New Label With {.Name = "StartupElapsed", .AutoSize = True, .Anchor = AnchorStyles.Left}

    Public Sub New()
        SuspendLayout()
        Text = "Launching F1 2020"
        Font = New Font("Segoe UI", 10)
        AutoScaleMode = AutoScaleMode.Dpi
        ClientSize = New Size(420, 170)
        FormBorderStyle = FormBorderStyle.FixedDialog
        StartPosition = FormStartPosition.Manual
        ShowInTaskbar = False : MinimizeBox = False : MaximizeBox = False
        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Padding = New Padding(16), .ColumnCount = 1, .RowCount = 4}
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.Percent, 100))
        layout.RowStyles.Add(New RowStyle(SizeType.Absolute, 12))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.Controls.Add(New Label With {.Text = "Starting F1 2020 in VR", .AutoSize = True, .Font = New Font(Font, FontStyle.Bold), .Margin = New Padding(3, 0, 3, 10)}, 0, 0)
        layout.Controls.Add(stage, 0, 1)
        layout.Controls.Add(New ProgressBar With {.Name = "StartupActivity", .Dock = DockStyle.Fill, .Style = ProgressBarStyle.Marquee, .MarqueeAnimationSpeed = 30, .AccessibleName = "Startup in progress"}, 0, 2)
        Dim footer As New TableLayoutPanel With {.Dock = DockStyle.Fill, .AutoSize = True, .ColumnCount = 2, .Margin = New Padding(0, 8, 0, 0)}
        footer.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        footer.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        Dim hide As New Button With {.Name = "HideLaunchProgress", .Text = "Hide", .AutoSize = True}
        AddHandler hide.Click, Sub() Close()
        CancelButton = hide
        footer.Controls.Add(elapsed, 0, 0) : footer.Controls.Add(hide, 1, 0)
        layout.Controls.Add(footer, 0, 3) : Controls.Add(layout)
        RefreshProgress("Starting the VR session…", TimeSpan.Zero)
        AutoScaleDimensions = New SizeF(96, 96)
        ResumeLayout(True)
    End Sub

    Protected Overrides Sub OnLoad(e As EventArgs)
        MyBase.OnLoad(e)
        CenterToParent() ' CenterParent only applies to modal dialogs.
    End Sub

    Protected Overrides ReadOnly Property ShowWithoutActivation As Boolean
        Get
            Return True
        End Get
    End Property

    Public Sub RefreshProgress(message As String, duration As TimeSpan)
        stage.Text = message
        elapsed.Text = $"Elapsed: {Math.Floor(duration.TotalMinutes):00}:{duration.Seconds:00}"
    End Sub
End Class

' Owned by the launcher window, never by the session process.
Public Class LaunchProgressMonitor
    Implements IDisposable
    <DllImport("user32.dll")> Private Shared Function AllowSetForegroundWindow(processId As UInteger) As Boolean
    End Function
    Private ReadOnly context As InstallContext
    Private ReadOnly popup As New LaunchProgressForm()
    Private ReadOnly timer As New System.Windows.Forms.Timer With {.Interval = 200}
    Private ReadOnly elapsed As Stopwatch = Stopwatch.StartNew()
    Private child As Process
    Private disposed As Boolean
    Public ReadOnly Property State As LaunchProgressState
    Public ReadOnly Property SessionProcess As Process
        Get
            Return child
        End Get
    End Property
    Public Event Completed()

    Public Sub New(owner As Form, context As InstallContext, start As ProcessStartInfo)
        Me.context = context
        Try
            popup.Show(owner) : popup.Update()
            Dim requestedUtc = DateTime.UtcNow
            child = Process.Start(start)
            If child Is Nothing Then Throw New IOException("The VR session could not start.")
            _State = New LaunchProgressState(child.Id, requestedUtc)
            ' The session process starts the game, which may then take the foreground.
            AllowSetForegroundWindow(CUInt(child.Id))
            AddHandler timer.Tick, AddressOf Poll
            timer.Start()
        Catch
            Dispose() : Throw
        End Try
    End Sub

    Private Sub Poll(sender As Object, e As EventArgs)
        If disposed Then Return
        ' Read the final status after seeing the exit, not just before it is written.
        Dim exited = child.HasExited
        State.Observe(SessionStatus.Read(SessionStatus.PathFor(context)), exited)
        If State.Finished Then
            Dispose()
            RaiseEvent Completed()
        ElseIf Not popup.IsDisposed Then
            popup.RefreshProgress(State.Message, elapsed.Elapsed)
        End If
    End Sub

    Public Sub Dispose() Implements IDisposable.Dispose
        If disposed Then Return
        disposed = True
        timer.Stop() : timer.Dispose()
        If Not popup.IsDisposed Then popup.Close()
        popup.Dispose()
        elapsed.Stop()
        ' The session process handle stays with the window (SessionProcess), which follows the session to its end.
    End Sub
End Class
