Imports System.Drawing
Imports System.Windows.Forms

' The bootstrap window: DIRT3VR's layout pieces (collapsible remembered sections, footer, appearance) around
' what F12020VR can do so far. Launch VR and Restore original files stay disabled until the F1 2020 session
' exists (ProJict 4fc4a27b); Launch starts the unmodified game.
Public Class MainForm
    Inherits LauncherForm

    Private ReadOnly context As InstallContext
    Private ReadOnly settings As LauncherSettings
    Private ReadOnly state As New SelectableStatusText With {.Name = "State", .Dock = DockStyle.Fill}
    Private ReadOnly notice As New SelectableStatusText With {.Name = "Notice", .Dock = DockStyle.Fill}
    Private ReadOnly runtimeChoice As New ComboBox With {.Name = "RuntimeMode", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 320}
    Private ReadOnly runtimeCheck As New Button With {.Name = "CheckRuntime", .Text = "Check runtime and headset", .AutoSize = True}
    Private ReadOnly diagnostics As New CheckBox With {.Name = "DiagnosticLogging", .Text = "Enable diagnostic logging", .AutoSize = True}
    Private ReadOnly desktop As New Button With {.Name = "Launch", .Text = "Launch", .AutoSize = True}
    Private ReadOnly vr As New Button With {.Name = "LaunchVr", .Text = "Launch VR", .AutoSize = True, .Enabled = False}
    Private ReadOnly save As New Button With {.Name = "SaveSettings", .Text = "Save settings", .AutoSize = True}
    Private ReadOnly recover As New Button With {.Name = "RestoreOriginalFiles", .Text = "Restore original files", .AutoSize = True, .Enabled = False}
    Private ReadOnly logs As New Button With {.Name = "OpenLogs", .Text = "Open logs", .AutoSize = True}
    Private ReadOnly headers As New List(Of SectionHeader)
    Private collapsedSectionTitles As String
    Private windowReady As Boolean

    Private Shared ReadOnly RuntimeModes As String() = {"system", "vdxr", "steamvr", "other"}

    Public Sub New(value As InstallContext)
        context = value
        Try
            settings = LauncherSettings.Load(context)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is System.Text.Json.JsonException
            settings = New LauncherSettings()
            notice.Text = "Stored preferences could not be loaded: " & ex.Message & " They remain unchanged until you save."
        End Try
        LauncherAppearance.Modern = settings.ModernInterface
        Text = "F12020VR " & BuildVersion & " — Bootstrap"
        Font = New Font("Segoe UI", 10)
        AutoScaleMode = AutoScaleMode.Dpi
        MinimumSize = New Size(560, 540)
        ClientSize = New Size(760, 600)
        StartPosition = FormStartPosition.CenterScreen

        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Padding = New Padding(20), .ColumnCount = 1, .RowCount = 5}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.Percent, 100))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.Controls.Add(New Label With {.Text = "F1 2020 VR", .Font = New Font(Font.FontFamily, 20, FontStyle.Bold), .AutoSize = True, .Margin = New Padding(0, 0, 0, 12)}, 0, 0)
        state.Margin = New Padding(0, 0, 0, 12)
        layout.Controls.Add(state, 0, 1)

        Dim page As New Panel With {.Dock = DockStyle.Fill, .AutoScroll = True}
        Dim body = LauncherLayout.Stack()
        BuildGame(body) : BuildRuntime(body) : BuildDiagnostics(body)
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
        AddHandler save.Click, Sub() Run(Sub()
                                             ReadSettings() : settings.Save(context)
                                             notice.Text = "Settings saved."
                                         End Sub)
        AddHandler logs.Click, Sub() Run(Sub()
                                             Dim folder = Path.Combine(context.UserRoot, "logs")
                                             Directory.CreateDirectory(folder)
                                             Process.Start(New ProcessStartInfo("explorer.exe", """" & folder & """") With {.UseShellExecute = False})?.Dispose()
                                         End Sub)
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
        RefreshState()
    End Sub

    Private Shared ReadOnly Property BuildVersion As String
        Get
            Return If(GetType(MainForm).Assembly.GetName().Version?.ToString(3), "0.0.0")
        End Get
    End Property

    Private Sub BuildGame(body As Control)
        Dim section = LauncherLayout.Section(body, "Game")
        LauncherLayout.Field(section, "Game folder", New Label With {.Text = context.GameRoot, .AutoSize = True, .Name = "GameFolder"})
        LauncherLayout.Field(section, "Executable", New Label With {.Text = InstallContext.ExecutableName & " (DirectX 11). VR does not use " & InstallContext.Dx12ExecutableName & ".", .AutoSize = True})
    End Sub

    Private Sub BuildRuntime(body As Control)
        Dim section = LauncherLayout.Section(body, "VR runtime")
        For Each mode In RuntimeModes
            runtimeChoice.Items.Add(If(mode = "system", VrRuntime.SystemName, If(mode = "other", VrRuntime.OtherName, VrRuntime.Label(mode))))
        Next
        runtimeChoice.SelectedIndex = Math.Max(0, Array.IndexOf(RuntimeModes, settings.RuntimeMode))
        LauncherLayout.StyleChoice(runtimeChoice, Me)
        LauncherLayout.Field(section, "OpenXR runtime", runtimeChoice)
        LauncherLayout.Field(section, "Headset", runtimeCheck)
    End Sub

    Private Sub BuildDiagnostics(body As Control)
        Dim section = LauncherLayout.Section(body, "Diagnostics")
        diagnostics.Checked = settings.DiagnosticLogging
        LauncherLayout.Field(section, "Logging", diagnostics)
    End Sub

    Private Sub ReadSettings()
        settings.RuntimeMode = RuntimeModes(Math.Max(0, runtimeChoice.SelectedIndex))
        settings.DiagnosticLogging = diagnostics.Checked
        settings.Validate()
    End Sub

    Private Sub RefreshState()
        Try
            context.ValidateGame()
            state.Text = "Supported F1 2020 found (Steam build 6711724). This bootstrap build starts the unmodified game; VR is not available yet."
        Catch ex As IOException
            state.Text = ex.Message
            desktop.Enabled = False
        End Try
    End Sub

    Private Sub Run(action As Action)
        Try
            action()
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is System.ComponentModel.Win32Exception
            notice.Text = ex.Message
        End Try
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
        Dim work = Screen.FromControl(Me).WorkingArea
        Dim saved = WindowPreferences.Load(context)
        Size = saved.Fit(work.Size, DeviceDpi, Size)
        Location = New Point(work.Left + (work.Width - Width) \ 2, work.Top + (work.Height - Height) \ 2)
        If saved.Maximized Then WindowState = FormWindowState.Maximized
        ' Start on Launch rather than in the selectable status text, which would show all of it selected.
        ActiveControl = If(desktop.Enabled, CType(desktop, Control), save)
        state.Select(0, 0) : notice.Select(0, 0)
        windowReady = True
    End Sub

    Protected Overrides Sub OnFormClosing(e As FormClosingEventArgs)
        MyBase.OnFormClosing(e)
        If e.Cancel OrElse Not windowReady Then Return
        Dim normal = If(WindowState = FormWindowState.Normal, Size, RestoreBounds.Size)
        Dim preferences = WindowPreferences.Capture(normal, DeviceDpi, WindowState = FormWindowState.Maximized)
        preferences.CollapsedSections = collapsedSectionTitles
        preferences.Save(context)
    End Sub

    ' Brings the window to the front when F12020VR is started again.
    Public Sub ShowFromBackground()
        If IsDisposed Then Return
        Show()
        If WindowState = FormWindowState.Minimized Then WindowState = FormWindowState.Normal
        Activate()
    End Sub
End Class
