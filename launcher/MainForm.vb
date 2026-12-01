Imports System.Drawing
Imports System.Windows.Forms

' The launcher window. Layout pieces from DIRT3VR (collapsible remembered sections, footer, appearance); the VR
' session runs in its own F12020VR.exe --launch process with a progress window, as in DiRT2VR (05d3cf9), so that
' closing this window never leaves game files changed.
Public Class MainForm
    Inherits LauncherForm

    Private ReadOnly context As InstallContext
    Private ReadOnly settings As LauncherSettings
    Private ReadOnly state As New SelectableStatusText With {.Name = "State", .Dock = DockStyle.Fill}
    Private ReadOnly notice As New SelectableStatusText With {.Name = "Notice", .Dock = DockStyle.Fill}
    Private ReadOnly runtimeChoice As New ComboBox With {.Name = "RuntimeMode", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 320}
    Private ReadOnly runtimeCheck As New Button With {.Name = "CheckRuntime", .Text = "Check runtime and headset", .AutoSize = True}
    Private ReadOnly windowChoice As New ComboBox With {.Name = "VrWindowSize", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private ReadOnly diagnostics As New CheckBox With {.Name = "DiagnosticLogging", .Text = "Enable diagnostic logging", .AutoSize = True}
    Private ReadOnly desktop As New Button With {.Name = "Launch", .Text = "Launch", .AutoSize = True}
    Private ReadOnly vr As New Button With {.Name = "LaunchVr", .Text = "Launch VR", .AutoSize = True}
    Private ReadOnly save As New Button With {.Name = "SaveSettings", .Text = "Save settings", .AutoSize = True}
    Private ReadOnly recover As New Button With {.Name = "RestoreOriginalFiles", .Text = "Restore original files", .AutoSize = True}
    Private ReadOnly logs As New Button With {.Name = "OpenLogs", .Text = "Open logs", .AutoSize = True}
    Private ReadOnly about As New Button With {.Name = "HelpAbout", .Text = "Help / About", .AutoSize = True, .Anchor = AnchorStyles.Right Or AnchorStyles.Top}
    Private ReadOnly headers As New List(Of SectionHeader)
    Private ReadOnly sessionWatch As New System.Windows.Forms.Timer With {.Interval = 1000}
    Private ReadOnly files As SessionFiles
    Private wheelGuard As SettingsWheelGuard
    Private monitor As LaunchProgressMonitor
    Private sessionProcess As Process
    Private busy As Boolean
    Private collapsedSectionTitles As String
    Private windowReady As Boolean

    Private Shared ReadOnly RuntimeModes As String() = {"system", "vdxr", "steamvr", "other"}

    Public Sub New(value As InstallContext)
        context = value
        files = New SessionFiles(context)
        Try
            settings = LauncherSettings.Load(context)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is System.Text.Json.JsonException
            settings = New LauncherSettings()
            notice.Text = "Stored preferences could not be loaded: " & ex.Message & " They remain unchanged until you save."
        End Try
        LauncherAppearance.Modern = settings.ModernInterface
        Text = "F12020VR " & BuildInfo.Version
        Icon = LauncherArt.AppIcon()
        Font = New Font("Segoe UI", 10)
        AutoScaleMode = AutoScaleMode.Dpi
        MinimumSize = New Size(600, 600)
        ClientSize = New Size(820, 680)
        StartPosition = FormStartPosition.CenterScreen

        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Padding = New Padding(20), .ColumnCount = 1, .RowCount = 5}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.Percent, 100))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.Controls.Add(BuildHeader(), 0, 0)
        state.Margin = New Padding(0, 0, 0, 12)
        layout.Controls.Add(state, 0, 1)

        Dim page As New Panel With {.Dock = DockStyle.Fill, .AutoScroll = True}
        Dim body = LauncherLayout.Stack()
        BuildGame(body) : BuildVr(body) : BuildDiagnostics(body)
        page.Controls.Add(body)
        layout.Controls.Add(page, 0, 2)
        headers.AddRange(FindHeaders(body))
        NewFeatures.Apply(layout)
        For Each heading In headers
            AddHandler heading.CollapsedChanged, Sub() collapsedSectionTitles = WindowPreferences.JoinSections(headers.Where(Function(h) h.Collapsed).Select(Function(h) h.Title))
        Next
        ApplyCollapsedSections(WindowPreferences.Load(context).CollapsedSections)
        layout.Controls.Add(notice, 0, 3)
        layout.Controls.Add(New LauncherFooter(desktop, vr, save, recover, logs), 0, 4)
        Controls.Add(layout)

        AddHandler desktop.Click, Sub() Run(Sub()
                                                ReadSettings()
                                                Using game = Session.LaunchDesktop(context, settings)
                                                    notice.Text = "F1 2020 is starting (process " & game.Id & "). No game files were changed."
                                                End Using
                                            End Sub)
        AddHandler vr.Click, Sub() Run(AddressOf LaunchVr)
        AddHandler save.Click, Sub() Run(Sub()
                                             ReadSettings() : settings.Save(context)
                                             notice.Text = "Settings saved."
                                         End Sub)
        AddHandler recover.Click, Async Sub() Await RestoreAsync(False)
        AddHandler logs.Click, Sub() Run(Sub() AboutForm.OpenFolder(Path.Combine(context.UserRoot, "logs")))
        AddHandler about.Click, Sub()
                                    Using dialog As New AboutForm(context)
                                        dialog.ShowDialog(Me)
                                    End Using
                                End Sub
        AddHandler runtimeCheck.Click, Async Sub()
                                           runtimeCheck.Enabled = False
                                           Try
                                               ReadSettings()
                                               notice.Text = "Checking " & VrRuntime.Label(settings.RuntimeMode) & "…"
                                               notice.Text = Await VrRuntime.ProbeAsync(context, settings)
                                           Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is UnauthorizedAccessException
                                               notice.Text = ex.Message
                                           Finally
                                               runtimeCheck.Enabled = True
                                           End Try
                                       End Sub
        AddHandler sessionWatch.Tick, Sub() WatchSession()
        RefreshState()
    End Sub

    ' The logo beside the name, with Help / About on the right.
    Private Function BuildHeader() As Control
        Dim header As New TableLayoutPanel With {.Dock = DockStyle.Fill, .AutoSize = True, .ColumnCount = 3, .RowCount = 1, .Margin = New Padding(0, 0, 0, 12)}
        header.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        header.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        header.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        header.Controls.Add(New PictureBox With {.Name = "Logo", .Image = LauncherArt.Logo(), .SizeMode = PictureBoxSizeMode.Zoom, .Size = New Size(84, 84), .Margin = New Padding(0, 0, 16, 0), .AccessibleName = "F12020VR logo"}, 0, 0)
        Dim names As New FlowLayoutPanel With {.AutoSize = True, .FlowDirection = FlowDirection.TopDown, .WrapContents = False, .Anchor = AnchorStyles.Left, .Margin = New Padding(0)}
        names.Controls.Add(New Label With {.Text = "F12020VR", .Font = New Font("Segoe UI", 20, FontStyle.Bold), .AutoSize = True, .Margin = New Padding(0)})
        names.Controls.Add(New Label With {.Name = "Subtitle", .Text = "VR for F1 2020 · version " & BuildInfo.Version & If(BuildInfo.Channel = "Experimental", " (Experimental)", ""), .AutoSize = True, .Margin = New Padding(2, 2, 0, 0)})
        header.Controls.Add(names, 1, 0)
        header.Controls.Add(about, 2, 0)
        Return header
    End Function

    Private Sub BuildGame(body As Control)
        Dim section = LauncherLayout.Section(body, "Game")
        LauncherLayout.Field(section, "Game folder", New Label With {.Text = context.GameRoot, .AutoSize = True, .Name = "GameFolder"})
        LauncherLayout.Field(section, "Executable", New Label With {.Text = InstallContext.ExecutableName & " (DirectX 11). VR does not use " & InstallContext.Dx12ExecutableName & ".", .AutoSize = True})
    End Sub

    Private Sub BuildVr(body As Control)
        Dim section = LauncherLayout.Section(body, "VR")
        For Each mode In RuntimeModes
            runtimeChoice.Items.Add(If(mode = "system", VrRuntime.SystemName, If(mode = "other", VrRuntime.OtherName, VrRuntime.Label(mode))))
        Next
        runtimeChoice.SelectedIndex = Math.Max(0, Array.IndexOf(RuntimeModes, settings.RuntimeMode))
        LauncherLayout.StyleChoice(runtimeChoice, Me)
        LauncherLayout.Field(section, "OpenXR runtime", runtimeChoice)
        LauncherLayout.Field(section, "Headset", runtimeCheck)
        For Each item In LauncherSettings.VrWindowSizes
            windowChoice.Items.Add(item.Width & " × " & item.Height)
        Next
        windowChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrWindowSizes, (settings.VrWindowWidth, settings.VrWindowHeight)))
        LauncherLayout.StyleChoice(windowChoice, Me)
        LauncherLayout.Field(section, "Game window", windowChoice)
        section.Controls.Add(New Label With {.Name = "VrWindowNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "During a VR session F1 2020 runs in a window of this size. Your display settings come back when the game closes."})
    End Sub

    Private Sub BuildDiagnostics(body As Control)
        Dim section = LauncherLayout.Section(body, "Diagnostics")
        diagnostics.Checked = settings.DiagnosticLogging
        LauncherLayout.Field(section, "Logging", diagnostics)
    End Sub

    Private Sub ReadSettings()
        settings.RuntimeMode = RuntimeModes(Math.Max(0, runtimeChoice.SelectedIndex))
        Dim chosen = LauncherSettings.VrWindowSizes(Math.Max(0, windowChoice.SelectedIndex))
        settings.VrWindowWidth = chosen.Width : settings.VrWindowHeight = chosen.Height
        settings.DiagnosticLogging = diagnostics.Checked
        settings.Validate()
    End Sub

    Private ReadOnly Property SessionActive As Boolean
        Get
            Return (sessionProcess IsNot Nothing AndAlso Not sessionProcess.HasExited) OrElse VrSession.Running()
        End Get
    End Property

    Private Sub RefreshState()
        Dim valid = False
        Try
            context.ValidateGame()
            valid = True
            state.Text = If(SessionActive, "A VR session is running. F12020VR restores the original files when F1 2020 closes.",
                            If(files.Pending, "Files from an earlier VR session have not been restored yet. Choose Restore original files.",
                               "Supported F1 2020 found (Steam build 6711724). Early build: Launch VR shows the game on a large screen in the headset; the 3D cockpit comes next."))
        Catch ex As IOException
            state.Text = ex.Message
        End Try
        Dim idle = Not busy AndAlso Not SessionActive
        desktop.Enabled = valid AndAlso idle AndAlso Not files.Pending
        vr.Enabled = valid AndAlso idle
        recover.Enabled = idle AndAlso files.Pending
    End Sub

    Private Sub LaunchVr()
        ReadSettings() : settings.Save(context)
        context.ValidateGame() : context.RequireClosed()
        If SessionActive Then Throw New IOException("A VR session is already running.")
        Dim start As New ProcessStartInfo(Environment.ProcessPath) With {.UseShellExecute = False}
        For Each item In {"--launch", "--quiet", "--game", context.GameRoot}
            start.ArgumentList.Add(item)
        Next
        monitor = New LaunchProgressMonitor(Me, context, start)
        sessionProcess = monitor.SessionProcess
        AddHandler monitor.Completed, Sub()
                                          Dim result = monitor.State
                                          notice.Text = If(result.WindowReady, "F1 2020 is running in a VR session. Its original files come back as soon as the game closes, even if you close this window.", result.Message)
                                          RefreshState()
                                      End Sub
        notice.Text = "Starting the VR session…"
        sessionWatch.Start()
        RefreshState()
    End Sub

    ' Follows the session process to its end, then shows its final report.
    Private Sub WatchSession()
        If sessionProcess Is Nothing OrElse Not sessionProcess.HasExited Then Return
        sessionWatch.Stop()
        Dim final = SessionStatus.Read(SessionStatus.PathFor(context))
        If final IsNot Nothing AndAlso final.ProcessId = sessionProcess.Id AndAlso (final.State = "Ready" OrElse final.State = "Failed") Then
            notice.Text = final.Message
        ElseIf monitor Is Nothing OrElse monitor.State Is Nothing OrElse monitor.State.WindowReady Then
            notice.Text = "The VR session stopped without a report. Open logs for details."
        End If
        sessionProcess.Dispose() : sessionProcess = Nothing
        RefreshState()
    End Sub

    ' automatic: when the window opens and an earlier session left files behind.
    Private Async Function RestoreAsync(automatic As Boolean) As Task
        If busy Then Return
        busy = True : RefreshState()
        Try
            notice.Text = "Restoring original files…"
            Await Task.Run(Sub()
                               context.RequireClosed()
                               VrSession.Exclusive(Sub() VrSession.Restore(context))
                           End Sub)
            notice.Text = If(automatic, "F12020VR restored the files an interrupted VR session had left changed.", "Original files restored.")
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is InvalidOperationException
            notice.Text = ex.Message
        Finally
            busy = False : RefreshState()
        End Try
    End Function

    Private Sub Run(action As Action)
        Try
            action()
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is System.ComponentModel.Win32Exception
            notice.Text = ex.Message
        End Try
        RefreshState()
    End Sub

    Private Shared Iterator Function FindHeaders(parent As Control) As IEnumerable(Of SectionHeader)
        For Each child As Control In parent.Controls
            If TypeOf child Is SectionHeader Then Yield DirectCast(child, SectionHeader)
            For Each nested In FindHeaders(child)
                Yield nested
            Next
        Next
    End Function

    Public ReadOnly Property SectionHeaders As IReadOnlyList(Of SectionHeader)
        Get
            Return headers
        End Get
    End Property

    Public Sub ApplyCollapsedSections(saved As String)
        Dim titles = WindowPreferences.SplitSections(saved)
        For Each header In headers
            header.Collapsed = titles.Contains(header.Title)
        Next
        collapsedSectionTitles = WindowPreferences.JoinSections(headers.Where(Function(h) h.Collapsed).Select(Function(h) h.Title))
    End Sub

    Protected Overrides Sub OnShown(e As EventArgs)
        MyBase.OnShown(e)
        wheelGuard = New SettingsWheelGuard(Me)
        Dim work = Screen.FromControl(Me).WorkingArea
        Dim saved = WindowPreferences.Load(context)
        Size = saved.Fit(work.Size, DeviceDpi, Size)
        Location = New Point(work.Left + (work.Width - Width) \ 2, work.Top + (work.Height - Height) \ 2)
        If saved.Maximized Then WindowState = FormWindowState.Maximized
        ' Start on Launch VR rather than in the selectable status text, which would show all of it selected.
        ActiveControl = If(vr.Enabled, CType(vr, Control), save)
        state.Select(0, 0) : notice.Select(0, 0)
        windowReady = True
        ' A session that stopped with the PC or its process leaves a journal: put the files back right away.
        If files.Pending AndAlso Not VrSession.Running() AndAlso Not InstallContext.GameRunning() Then
            Dim pending = RestoreAsync(True)
        ElseIf VrSession.Running() Then
            sessionWatch.Start()
        End If
    End Sub

    Protected Overrides Sub OnFormClosing(e As FormClosingEventArgs)
        MyBase.OnFormClosing(e)
        If e.Cancel OrElse Not windowReady Then Return
        Dim normal = If(WindowState = FormWindowState.Normal, Size, RestoreBounds.Size)
        Dim preferences = WindowPreferences.Capture(normal, DeviceDpi, WindowState = FormWindowState.Maximized)
        preferences.CollapsedSections = collapsedSectionTitles
        preferences.Save(context)
    End Sub

    Protected Overrides Sub OnFormClosed(e As FormClosedEventArgs)
        sessionWatch.Stop()
        monitor?.Dispose()
        ' Only the handle: the session process keeps running and restores the files when the game closes.
        sessionProcess?.Dispose()
        wheelGuard?.Dispose()
        MyBase.OnFormClosed(e)
    End Sub

    ' Brings the window to the front when F12020VR is started again.
    Public Sub ShowFromBackground()
        If IsDisposed Then Return
        Show()
        If WindowState = FormWindowState.Minimized Then WindowState = FormWindowState.Normal
        Activate()
    End Sub
End Class
