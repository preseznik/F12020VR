Imports System.Drawing
Imports System.Windows.Forms

' The launcher window. Layout pieces from DIRT3VR (collapsible remembered sections, footer, appearance); the VR
' session runs in its own F12020VR.exe --launch process with a progress window, as in DiRT2VR (05d3cf9), so that
' closing this window never leaves game files changed.
Partial Public Class MainForm
    Inherits LauncherForm

    Private ReadOnly context As InstallContext
    Private ReadOnly settings As LauncherSettings
    Private ReadOnly state As New SelectableStatusText With {.Name = "State", .Dock = DockStyle.Fill}
    Private ReadOnly notice As New SelectableStatusText With {.Name = "Notice", .Dock = DockStyle.Fill}
    Private ReadOnly runtimeChoice As New ComboBox With {.Name = "RuntimeMode", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 320}
    Private ReadOnly runtimeCheck As New Button With {.Name = "CheckRuntime", .Text = "Check runtime and headset", .AutoSize = True}
    ' Settings > Paths and runtime: the chosen runtime's .json (VDXR's and SteamVR's are found on their own).
    Private ReadOnly runtimeFile As New Label With {.Name = "RuntimeFile", .AutoSize = True, .UseMnemonic = False, .Margin = New Padding(0, 6, 8, 0)}
    Private ReadOnly runtimeBrowse As New Button With {.Name = "BrowseRuntime", .Text = "Browse…", .AutoSize = True}
    Private ReadOnly chooseGame As New Button With {.Name = "ChooseGameFolder", .Text = "Choose game folder…", .AutoSize = True}
    Private steamManifest As String = "", vdxrManifest As String = "", otherManifest As String = ""
    Private ReadOnly windowChoice As New ComboBox With {.Name = "VrWindowSize", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private ReadOnly stereo As New CheckBox With {.Name = "VrStereo", .Text = "Head-tracked 3D while driving", .AutoSize = True}
    Private ReadOnly vr3dCarViews As New CheckBox With {.Name = "Vr3dCarViews", .Text = "Also in the nose and chase cameras", .AutoSize = True}
    Private ReadOnly vr3dCinematic As New CheckBox With {.Name = "Vr3dCinematic", .Text = "Also in replays and TV cameras", .AutoSize = True}
    Private ReadOnly steadyCamera As New CheckBox With {.Name = "VrSteadyCamera", .Text = "Steady camera: no G-force head movement or camera shake", .AutoSize = True}
    Private ReadOnly scaleChoice As New ComboBox With {.Name = "VrRenderScale", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private ReadOnly skipVideos As New CheckBox With {.Name = "SkipIntroVideos", .Text = "Skip the intro logos and transition videos", .AutoSize = True}
    Private ReadOnly lighterReflections As New CheckBox With {.Name = "LighterReflections", .Text = "Lighter mirrors and car reflections", .AutoSize = True}
    ' Graphics > Resolution: the 3D field of view kept (DIRT3VR's slider) and helmet view, which crops only the top and bottom.
    Private fieldOfView As ValueSlider
    Private ReadOnly helmetView As New CheckBox With {.Name = "VrHelmetView", .Text = "Helmet view: crop only the top and bottom", .AutoSize = True}
    ' Graphics > Performance > Recommendation: the last 3D session's measured frame rate and Recommend for this PC.
    Private ReadOnly lastSession As New Label With {.Name = "LastVrSession", .AutoSize = True, .UseMnemonic = False, .Margin = New Padding(0, 0, 0, 8)}
    Private ReadOnly recommendButton As New Button With {.Name = "RecommendGraphics", .Text = "Recommend for this PC", .AutoSize = True}
    Private ReadOnly undoRecommend As New Button With {.Name = "UndoRecommendation", .Text = "Undo", .AutoSize = True, .Enabled = False}
    Private recommendUndo As (Scale As Integer, Lighter As Boolean, Quality As Dictionary(Of String, String))?
    ' Graphics > Quality: F1 2020's own options for VR sessions (GraphicsQuality.vb).
    Private vrQuality As QualityChoices
    Private ReadOnly qualityUndo As New Button With {.Name = "UndoQualityPreset", .Text = "Undo preset", .AutoSize = True, .Enabled = False}
    Private ReadOnly antiAliasingChoice As New ComboBox With {.Name = "VrAntiAliasing", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private ReadOnly dlssModeChoice As New ComboBox With {.Name = "VrDlssMode", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private dlssSharpness As ValueSlider
    Private qualityBefore As Dictionary(Of String, String)
    Private ReadOnly upscale As New CheckBox With {.Name = "VrUpscale", .Text = "Upscale with AMD FidelityFX Super Resolution 1 below 100 %", .AutoSize = True}
    Private ReadOnly sharedOncePerPair As New CheckBox With {.Name = "SharedOncePerPair", .Text = "Mirrors and reflections once per stereo pair (experimental)", .AutoSize = True}
    Private ReadOnly frameGeneration As New CheckBox With {.Name = "FrameGeneration", .Text = "Frame generation 2x (experimental)", .AutoSize = True}
    Private ReadOnly tabs As New ModernTabs With {.Name = "LauncherTabs", .Dock = DockStyle.Fill}
    Private ReadOnly hudFollow As New CheckBox With {.Name = "HudFollow", .Text = "Follow my view (off: stays where you recentered)", .AutoSize = True}
    Private hudDistance As ValueSlider
    Private hudSize As ValueSlider
    ' Graphics > VR screen: distance in 0.5 m steps, size in 10 % steps (LauncherSettings.VrScreenDistanceCm, VrScreenSize).
    Private screenDistance As ValueSlider
    Private screenSize As ValueSlider
    Private hudUp As ValueSlider
    Private hudRight As ValueSlider
    ' The Controls tab (ControlsTab.vb).
    Private controlsTab As ControlsTab
    Private seatUp As ValueSlider
    Private seatForward As ValueSlider
    Private seatRight As ValueSlider
    Private ReadOnly diagnostics As New CheckBox With {.Name = "DiagnosticLogging", .Text = "Enable diagnostic logging", .AutoSize = True}
    Private ReadOnly performanceDisplay As New ComboBox With {.Name = "PerformanceDisplay", .AccessibleName = "FPS, GPU and CPU usage in the headset", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private ReadOnly desktop As New Button With {.Name = "Launch", .Text = "Launch", .AutoSize = True}
    Private ReadOnly vr As New Button With {.Name = "LaunchVr", .Text = "Launch VR", .AutoSize = True}
    ' While a VR session runs, beside End session (SessionRequests).
    Private ReadOnly stopVrButton As New Button With {.Name = "StopVr", .Text = "Stop VR", .AutoSize = True, .Visible = False}
    Private ReadOnly save As New Button With {.Name = "SaveSettings", .Text = "Save settings", .AutoSize = True}
    Private ReadOnly recover As New Button With {.Name = "RestoreOriginalFiles", .Text = "Restore original files", .AutoSize = True}
    Private ReadOnly logs As New Button With {.Name = "OpenLogs", .Text = "Open logs", .AutoSize = True}
    Private ReadOnly cleanUpButton As New Button With {.Name = "CleanUp", .Text = "Clean up…", .AutoSize = True}
    Private ReadOnly cleanupTimer As New System.Windows.Forms.Timer With {.Interval = 3600000}
    Private ReadOnly about As New Button With {.Name = "HelpAbout", .Text = "?", .AutoSize = False, .Size = New Size(36, 36), .AccessibleName = "Help / About", .Margin = New Padding(0)}
    ' Settings > Launcher preferences.
    Private ReadOnly modernInterface As New AppearanceSwitch()
    Private ReadOnly tutorial As New AppearanceSwitch("On · Full explanations", "Off · Brief") With {.Name = "Tutorial", .AccessibleName = "Tutorial"}
    ' Graphics preset, where Quality settings' preset row goes.
    Private presetSection As VerticalStack
    ' Programmatic changes (the in-game menu's saved seat and HUD) that are not the player's unsaved edits.
    Private quietChanges As Boolean
    ' Graphics > Desktop (DesktopGraphics.vb).
    Private ReadOnly desktopMode As New ComboBox With {.Name = "DesktopDisplayMode", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly desktopResolution As New ComboBox With {.Name = "DesktopResolution", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly desktopVSync As New ComboBox With {.Name = "DesktopVSync", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly desktopAntiAliasing As New ComboBox With {.Name = "DesktopAntiAliasing", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly desktopResolutions As New List(Of String)
    Private desktopQuality As QualityChoices
    ' Launcher > Session's launch mode (DirectStart.vb).
    Private ReadOnly directStart As New DirectStartPicker()
    Private ReadOnly directAssists As New DirectAssistsPicker()
    ' The settings as last saved (JSON), for "Replace the unsaved changes?" before a profile or the defaults.
    Private savedSettings As String
    ' Shown when the startup check found a newer release (DIRT3VR's header notice); opens Help / About to install it.
    Private ReadOnly updateNotice As New Button With {.Name = "UpdateAvailable", .AutoSize = True, .Visible = False, .Margin = New Padding(0, 0, 8, 0)}
    Private ReadOnly tips As New ToolTip()
    Private ReadOnly lifetime As New Threading.CancellationTokenSource()
    Private availableUpdate As ReleaseUpdate
    Private ReadOnly headers As New List(Of SectionHeader)
    Private ReadOnly sessionWatch As New System.Windows.Forms.Timer With {.Interval = 1000}
    ' The notification-area icon while the window is closed during a session (DIRT3VR's), and the pause before F12020VR
    ' quits after that session so its last message can show.
    Private ReadOnly background As BackgroundHost
    Private ReadOnly exitTimer As New System.Windows.Forms.Timer With {.Interval = 6000}
    Private ReadOnly files As SessionFiles
    Private wheelGuard As SettingsWheelGuard
    Private monitor As LaunchProgressMonitor
    Private sessionProcess As Process
    ' Whether a Normal Launch session's renderer explanation is already shown.
    Private rendererShown As Boolean
    Private busy As Boolean
    Private collapsedSectionTitles As String
    Private windowReady As Boolean

    Private Shared ReadOnly RuntimeModes As String() = {"system", "vdxr", "steamvr", "other"}

    Public Sub New(value As InstallContext)
        context = value
        files = New SessionFiles(context)
        Try
            settings = LauncherSettings.Load(context)
            ' The in-game menu's last save, if no session took it in yet.
            If settings.ImportMenuFiles(context) Then settings.Save(context)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is System.Text.Json.JsonException
            settings = New LauncherSettings()
            notice.Text = "Stored preferences could not be loaded: " & ex.Message & " They remain unchanged until you save."
        End Try
        LauncherAppearance.Modern = settings.ModernInterface
        ' GRID Autosport VR's window: "<name> — <channel>", 900 × 720.
        Text = "F12020VR — " & BuildInfo.Channel
        Icon = LauncherArt.AppIcon()
        Font = New Font("Segoe UI", 10)
        AutoScaleMode = AutoScaleMode.Dpi
        MinimumSize = New Size(560, 540)
        ClientSize = New Size(900, 720)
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

        ' The tabs in GRID Autosport VR's order. Each page scrolls on its own; from 1060 px wide its sections stand in two
        ' columns (ResponsiveColumns).
        Dim launcherPage = AddColumnsPage(tabs, "Launcher", AboutForm.HelpDirect)
        BuildSession(launcherPage.First) : BuildAssists(launcherPage.First) : BuildBeforeLaunch(launcherPage.Second)
        Dim graphics = AddColumnsPage(tabs, "Graphics", AboutForm.HelpGraphics)
        BuildGraphicsPreset(graphics.First) : BuildVrRendering(graphics.First) : BuildDesktop(graphics.First)
        BuildHud(graphics.Second) : BuildVrScreen(graphics.Second) : BuildQuality(graphics.Second) : BuildDesktopQuality(graphics.Second)
        Dim controlsTabs = AddSubTabs(tabs, "Controls")
        controlsTab = New ControlsTab(Me, context, settings, Sub(text) notice.Text = text, tips)
        controlsTab.BuildRecenter(AddTabPage(controlsTabs, "VR", AboutForm.HelpControls))
        controlsTab.BuildControllers(AddTabPage(controlsTabs, "Driving", AboutForm.HelpDriving))
        Dim seat = AddTabPage(controlsTabs, "Seat", AboutForm.HelpHud)
        BuildSeat(seat) : controlsTab.BuildSeatMenu(seat)
        Dim settingsPage = AddColumnsPage(tabs, "Settings", AboutForm.HelpRuntime)
        BuildPaths(settingsPage.First) : BuildHeadsetCheck(settingsPage.First) : BuildCompatibility(settingsPage.First) : BuildDiagnostics(settingsPage.First)
        BuildPreferences(settingsPage.Second) : BuildProfiles(settingsPage.Second)
        layout.Controls.Add(tabs, 0, 2)
        headers.AddRange(FindHeaders(tabs))
        NewFeatures.Apply(layout)
        ' Simple view's Quick start page (SimpleView.vb) borrows controls from these tabs.
        InitializeViews()
        ' Settings > Launcher preferences > Tutorial: brief notes unless it is on (TutorialNote).
        TutorialNote.Apply(Me, settings.Tutorial)
        For Each heading In headers
            AddHandler heading.CollapsedChanged, Sub() collapsedSectionTitles = WindowPreferences.JoinSections(headers.Where(Function(h) h.Collapsed).Select(Function(h) h.Title))
        Next
        ApplyCollapsedSections(WindowPreferences.Load(context).CollapsedSections)
        layout.Controls.Add(notice, 0, 3)
        layout.Controls.Add(New LauncherFooter(desktop, vr, save, recover, logs, stopVrButton), 0, 4)
        Controls.Add(layout)
        WatchForChanges(tabs)
        background = New BackgroundHost(Me, AddressOf ShowFromBackground, AddressOf StopVrKeepPlaying, AddressOf EndSession,
                                        Function() SessionRequests.VrState(RunningStatus()))
        AddHandler Disposed, Sub()
                                 exitTimer.Dispose() : background.Dispose()
                             End Sub
        AddHandler exitTimer.Tick, Sub()
                                       exitTimer.Stop()
                                       If background.Active AndAlso Not SessionActive Then Close()
                                   End Sub

        AddHandler desktop.Click, Sub() Run(Sub()
                                                ReadSettings()
                                                If VrSession.DesktopNeedsSession(settings, DrivingControls.TryLoad(context)) Then
                                                    LaunchDesktopSession()
                                                Else
                                                    Using game = Session.LaunchDesktop(context, settings)
                                                        notice.Text = "F1 2020 is starting (process " & game.Id & "). No game files were changed."
                                                    End Using
                                                End If
                                            End Sub)
        AddHandler vr.Click, Sub()
                                 If SessionActive Then EndSession() Else Run(AddressOf LaunchVr)
                             End Sub
        AddHandler stopVrButton.Click, Sub() StopVrKeepPlaying()
        AddHandler save.Click, Sub() Run(Sub()
                                             ReadSettings() : settings.Save(context) : RememberSavedSettings()
                                             notice.Text = "Settings saved. Settings profiles were not changed." & controlsTab.Commit()
                                         End Sub)
        AddHandler recover.Click, Async Sub() Await RestoreAsync(False)
        AddHandler logs.Click, Sub() Run(Sub() AboutForm.OpenFolder(Path.Combine(context.UserRoot, "logs")))
        AddHandler cleanUpButton.Click, Async Sub() Await CleanUpAsync()
        AddHandler about.Click, Sub() ShowAbout()
        AddHandler updateNotice.Click, Sub() ShowAbout()
        AddHandler Shown, Async Sub() Await StartupUpdateCheckAsync()
        ' Old session logs and installed update downloads go in the background, at most once a day (LogCleanup.vb), also
        ' while the launcher stays open in the notification area (GRID2VR's DownloadCleanup.WhileOpen): an hourly look that
        ' does nothing within a day of the last cleanup or while a session runs.
        AddHandler Shown, Async Sub()
                              If Not LogCleanup.AtStartup Then Return
                              Await LogCleanup.RunAsync(context)
                              cleanupTimer.Start()
                          End Sub
        AddHandler cleanupTimer.Tick, Async Sub() Await LogCleanup.RunAsync(context)
        AddHandler FormClosed, Sub() cleanupTimer.Dispose()
        AddHandler runtimeCheck.Click, Async Sub()
                                           runtimeCheck.Enabled = False
                                           Try
                                               ReadSettings()
                                               notice.Text = "Checking " & VrRuntime.Label(settings.RuntimeMode) & "…"
                                               notice.Text = Await VrRuntime.ProbeAsync(context, settings, confirm:=Function(request) VrLayerRecoveryForm.Confirm(request, Me))
                                           Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is UnauthorizedAccessException
                                               notice.Text = ex.Message
                                           Finally
                                               runtimeCheck.Enabled = True
                                           End Try
                                       End Sub
        AddHandler sessionWatch.Tick, Sub() WatchSession()
        RememberSavedSettings()
        RefreshState()
    End Sub

    ' GRID Autosport VR's header (LauncherHeader.cs): the logo and name, then on the right the channel and version, an
    ' update notice when there is one, Simple | Advanced, and ? for Help / About (F1 opens it too).
    Private Function BuildHeader() As Control
        Dim header As New TableLayoutPanel With {.Name = "LauncherHeader", .Dock = DockStyle.Fill, .AutoSize = True, .ColumnCount = 6, .RowCount = 1, .Margin = New Padding(0, 0, 0, 8)}
        header.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        header.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        For column = 2 To 5
            header.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        Next
        header.Controls.Add(New PictureBox With {.Name = "Logo", .Image = LauncherArt.Logo(), .SizeMode = PictureBoxSizeMode.Zoom, .Size = New Size(64, 64), .Margin = New Padding(0, 0, 12, 0), .AccessibleName = "F12020VR logo"}, 0, 0)
        header.Controls.Add(New Label With {.Name = "Title", .Text = "F1 2020 VR", .Font = New Font("Segoe UI", 20, FontStyle.Bold), .AutoSize = False, .AutoEllipsis = True,
                                            .Dock = DockStyle.Fill, .TextAlign = ContentAlignment.MiddleLeft, .MinimumSize = New Size(1, 44), .Margin = New Padding(0)}, 1, 0)
        Dim channel As New Label With {.Name = "Channel", .Text = BuildInfo.Channel & " " & BuildInfo.Version, .Tag = "hint", .AutoSize = True, .Anchor = AnchorStyles.Right, .Margin = New Padding(8, 0, 8, 0)}
        header.Controls.Add(channel, 2, 0)
        updateNotice.Anchor = AnchorStyles.Right
        header.Controls.Add(updateNotice, 3, 0)
        viewPicker.Anchor = AnchorStyles.Right
        header.Controls.Add(viewPicker, 4, 0)
        about.Anchor = AnchorStyles.Right
        tips.SetToolTip(about, "Help / About: instructions, version and updates (F1)")
        header.Controls.Add(about, 5, 0)
        Return header
    End Function

    ' DLSS mode and sharpening apply to DLSS only.
    Private Sub ShowDlssChoices()
        Dim dlss = LauncherSettings.VrAntiAliasingModes(Math.Max(0, antiAliasingChoice.SelectedIndex)) = "dlss"
        dlssModeChoice.Enabled = dlss : dlssSharpness.Enabled = dlss
    End Sub

    ' A note under a section's fields: its brief line (or none) and its full explanation, shown with Settings > Launcher
    ' preferences > Tutorial (TutorialNote).
    Private Shared Function Info(name As String, brief As String, full As String) As Label
        Return New TutorialNote(name, brief, full)
    End Function

    ' A tab page with its own scrolling stack of sections, and its Instructions link (DIRT3VR) at the top.
    Private Function AddTabPage(owner As TabControl, title As String, Optional topic As String = Nothing) As VerticalStack
        ' A tab's text shows "&" as written (the native tab control would take it for a shortcut key).
        Dim page As New TabPage(title.Replace("&", "&&")) With {.Name = title.Replace(" ", "") & "Page", .UseVisualStyleBackColor = False, .Padding = New Padding(12), .AutoScroll = True}
        Dim body = LauncherLayout.Stack()
        page.Controls.Add(body) : owner.TabPages.Add(page)
        If topic IsNot Nothing Then
            Dim link = LauncherLayout.HelpLink(Sub() ShowAbout(topic))
            link.Tag = topic : link.AccessibleName = "Instructions: " & topic : link.Margin = New Padding(0, 0, 0, 6)
            body.Controls.Add(link)
        End If
        Return body
    End Function

    ' A tab page whose sections stand in two columns on wide windows.
    Private Function AddColumnsPage(owner As TabControl, title As String, Optional topic As String = Nothing) As ResponsiveColumns
        Dim columns As New ResponsiveColumns()
        AddTabPage(owner, title, topic).Controls.Add(columns)
        Return columns
    End Function

    ' A tab page holding its own row of tabs (Controls: VR, Driving, Seat).
    Private Shared Function AddSubTabs(owner As TabControl, title As String) As ModernTabs
        Dim inner As New ModernTabs With {.Name = title.Replace(" ", "") & "Tabs", .Dock = DockStyle.Fill}
        Dim page As New TabPage(title) With {.Name = title.Replace(" ", "") & "Page", .UseVisualStyleBackColor = False, .Padding = New Padding(6)}
        page.Controls.Add(inner) : owner.TabPages.Add(page)
        Return inner
    End Function

    ' Launcher > Difficulty and assists: AI difficulty, assists, damage and flashbacks for Practice and Race (DirectAssists.vb).
    Private Sub BuildAssists(body As Control)
        Dim section = LauncherLayout.Section(body, "Difficulty and assists")
        directAssists.Build(section, Me)
        directAssists.Show(settings)
        section.Controls.Add(Info("DirectAssistsNote", "", "For Practice and Race. Game setting keeps what you chose in F1 2020 (Settings > Gameplay and Assists); the others apply to the launched session only and don't change F1 2020's settings. As in the game, ABS can only be off with braking assist off. AI difficulty runs from 0 (easiest) to 110 (hardest)."))
        AddHandler directStart.Changed, Sub() directAssists.Enable(directStart.ChosenMode <> "normal")
        directAssists.Enable(directStart.ChosenMode <> "normal")
    End Sub

    ' Launcher > Session: what Launch VR shows in 3D, and the videos it skips.
    Private Sub BuildSession(body As Control)
        Dim section = LauncherLayout.Section(body, "Session")
        directStart.Build(section, Me)
        directStart.Show(settings)
        section.Controls.Add(Info("DirectStartNote", "Practice and Race start on the grid; Normal opens F1 2020's menus.", "Practice and Race start F1 2020 straight on the grid at the chosen track, with Launch and with Launch VR, through the game's own benchmark start: F12020VR leaves the chosen driver's car to you, and the other cars race it. The car uses its default setup and your driving controls (Controls > Driving, and F1 2020's own for actions you didn't bind). After the finish F1 2020 quits, or starts the same session again. The race's results and screenshots that the benchmark start saves are removed afterwards. Normal opens the game's menus for careers, Grand Prix, Time Trial and multiplayer."))
        stereo.Checked = settings.VrStereo
        LauncherLayout.Field(section, "3D", stereo)
        ' Per-part 3D: the cockpit is always 3D with the box above; the other parts can stay on the flat screen.
        vr3dCarViews.Checked = settings.Vr3dCarViews : vr3dCinematic.Checked = settings.Vr3dCinematic
        LauncherLayout.Field(section, "3D views", vr3dCarViews)
        LauncherLayout.Field(section, "", vr3dCinematic)
        section.Controls.Add(Info("Vr3dNote", "", "The cockpit and T-cam are 3D whenever 3D is on. Intro videos, menus and loading screens stay on the flat screen in front of you, and so do the nose and chase cameras or replays' TV cameras when their box is off. The Toggle VR key (Controls > VR) switches between 3D and the flat screen at any time."))
        vr3dCarViews.Enabled = stereo.Checked : vr3dCinematic.Enabled = stereo.Checked
        AddHandler stereo.CheckedChanged, Sub()
                                              vr3dCarViews.Enabled = stereo.Checked : vr3dCinematic.Enabled = stereo.Checked
                                          End Sub
        skipVideos.Checked = settings.SkipIntroVideos
        LauncherLayout.Field(section, "Videos", skipVideos)
        section.Controls.Add(Info("SkipVideosNote", "", "Skips F1 2020's intro logos and the videos between menus, in VR and with Launch. The game's files come back when it closes."))
    End Sub

    ' Launcher > Before you launch (GRID Autosport VR's notes column).
    Private Sub BuildBeforeLaunch(body As Control)
        Dim section = LauncherLayout.Section(body, "Before you launch")
        section.Controls.Add(Info("BeforeLaunchNote", "Start your headset's software first. In 3D: F11 recenters, Tab opens the seat and HUD menu.", "Start your headset's software first: Virtual Desktop for VDXR, or SteamVR with the headset connected. Then choose Launch VR. F1 2020 opens on a flat screen in front of you for its menus; races are in head-tracked 3D." & vbCrLf & vbCrLf &
            "Sit as you drive and press the recenter key (F11 unless you changed it under Controls > VR) to centre the view. In 3D, Tab or the left-stick click opens the seat and HUD menu." & vbCrLf & vbCrLf &
            "Launch starts F1 2020 on the monitor as usual. Either way F12020VR puts the game's files back when the game closes; Restore original files does it by hand after a crash."))
    End Sub

    ' Graphics > Graphics preset: the VR quality preset (moved here from Quality settings), Recommend for this PC and the
    ' last 3D session's measurement.
    Private Sub BuildGraphicsPreset(body As Control)
        presetSection = LauncherLayout.Section(body, "Graphics preset")
        presetSection.Controls.Add(qualityUndo)
        presetSection.Controls.Add(lastSession)
        Dim buttons As New FlowLayoutPanel With {.Name = "RecommendButtons", .AutoSize = True, .WrapContents = False, .Margin = New Padding(0)}
        buttons.Controls.Add(recommendButton) : buttons.Controls.Add(undoRecommend)
        LauncherLayout.Field(presetSection, "Recommend", buttons)
        presetSection.Controls.Add(Info("RecommendNote", "", "Reads the last 3D session's measured frame rate. If that session ran the same 3D field of view, VR quality, anti-aliasing and performance settings, then when the GPU held the frame rate back it turns on Lighter mirrors and car reflections, brings heavier options down to VR Balanced, or lowers the 3D render scale (below 80%, VR Performance first); when the GPU had plenty to spare it raises the scale a step; when the CPU was the limit it lowers crowd, mirrors, particles and ground cover a step (a lower scale wouldn't help). One kind of change at a time. It changes only the controls: Undo brings them back, and nothing is kept until Save settings or Launch VR."))
        AddHandler recommendButton.Click, Sub() RecommendGraphics()
        AddHandler undoRecommend.Click, Sub() UndoRecommendation()
        UpdateLastSession()
    End Sub

    ' Graphics > VR rendering: the 3D render size and field of view, anti-aliasing, the steady camera and the performance
    ' options (docs/research/performance.md, each-eye.md, camera-modifiers.md).
    Private Sub BuildVrRendering(body As Control)
        Dim section = LauncherLayout.Section(body, "VR rendering")
        For Each item In LauncherSettings.VrRenderScales
            scaleChoice.Items.Add(item & "%")
        Next
        Dim scaleIndex = Array.IndexOf(LauncherSettings.VrRenderScales, settings.VrRenderScale)
        scaleChoice.SelectedIndex = If(scaleIndex >= 0, scaleIndex, Array.IndexOf(LauncherSettings.VrRenderScales, 100))
        LauncherLayout.StyleChoice(scaleChoice, Me)
        LauncherLayout.Field(section, "3D render scale", scaleChoice)
        section.Controls.Add(Info("VrRenderScaleNote", "", "In 3D, F1 2020 renders at the headset's per-eye resolution times this scale (Settings > Headset check shows it). Lower it for a higher frame rate."))
        upscale.Checked = settings.VrUpscale
        LauncherLayout.Field(section, "Upscaling", upscale)
        section.Controls.Add(Info("VrUpscaleNote", "", "Below 100 %, FSR 1 enlarges each eye's picture to the headset's full resolution and sharpens it, instead of the headset's plain stretch: edges and small text stay crisper. It works within each frame, so it suits 3D. It takes about 0.1 ms per eye on an RTX 4080 SUPER, longer on slower GPUs."))
        fieldOfView = New ValueSlider("VrFieldOfView", LauncherSettings.MinimumFieldOfView(settings.VrHelmetView), 100,
                                      Math.Clamp(settings.VrFieldOfView, LauncherSettings.MinimumFieldOfView(settings.VrHelmetView), 100), " %")
        LauncherLayout.Field(section, "3D field of view", fieldOfView)
        helmetView.Checked = settings.VrHelmetView
        helmetView.Enabled = settings.VrHelmetView OrElse fieldOfView.Value < 100
        section.Controls.Add(helmetView)
        section.Controls.Add(Info("VrFieldOfViewNote", "", "Below 100 % the edges of each eye's view are cut off and F1 2020 renders that many fewer pixels, without stretching the picture, for a higher frame rate. Helmet view cuts only the top and bottom, like looking out of a helmet, and goes down to 50 %; without it the field of view stops at 70 %."))
        AddHandler fieldOfView.ValueChanged, Sub() helmetView.Enabled = helmetView.Checked OrElse fieldOfView.Value < 100
        ' Helmet view goes down to 50 %; unticking it moves a lower value back up to 70 %.
        AddHandler helmetView.CheckedChanged, Sub()
                                                  fieldOfView.Minimum = LauncherSettings.MinimumFieldOfView(helmetView.Checked)
                                                  helmetView.Enabled = helmetView.Checked OrElse fieldOfView.Value < 100
                                              End Sub
        antiAliasingChoice.Items.AddRange({"CMAA2", "DLSS (NVIDIA RTX, experimental)", "Off"})
        antiAliasingChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrAntiAliasingModes, settings.VrAntiAliasing))
        LauncherLayout.StyleChoice(antiAliasingChoice, Me)
        LauncherLayout.Field(section, "Anti-aliasing in 3D", antiAliasingChoice)
        ' DLSS's mode and sharpening (src/dlss_settings.h), for DLSS only.
        dlssModeChoice.Items.AddRange({"Quality", "Balanced", "Performance", "Ultra Performance"})
        dlssModeChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrDlssModes, settings.VrDlssMode))
        LauncherLayout.StyleChoice(dlssModeChoice, Me)
        LauncherLayout.Field(section, "DLSS mode", dlssModeChoice)
        dlssSharpness = New ValueSlider("VrDlssSharpness", 0, 10, Math.Clamp(settings.VrDlssSharpness \ 10, 0, 10),
                                        valueLabels:=Enumerable.Range(0, 11).Select(Function(tick) If(tick = 0, "Off", (tick * 10).ToString(Globalization.CultureInfo.InvariantCulture) & " %")).ToArray())
        LauncherLayout.Field(section, "DLSS sharpening", dlssSharpness)
        AddHandler antiAliasingChoice.SelectedIndexChanged, Sub() ShowDlssChoices()
        ShowDlssChoices()
        section.Controls.Add(Info("VrAntiAliasingNote", "DLSS needs an NVIDIA RTX card: calmer edges, a softer picture.", "CMAA2 is F1 2020's own edge smoothing within each frame: it removes most stair-stepped edges for about 3 % of the frame rate, but thin edges still crawl when you move. DLSS (NVIDIA RTX cards) also smooths edges over time, so fences and posts stay calm, but the picture is softer and fast-passing trees can smear. For DLSS both eyes render the same, wider field of view (about a quarter more pixels with most headsets), smaller by the DLSS mode: Quality renders two thirds of each side, about the cost of CMAA2; Balanced 58 %, Performance half and Ultra Performance a third, each faster and softer. DLSS sharpening adds DLSS's own sharpening, Off as in F1 2020. The first 3D session with DLSS learns your headset's field of view, so that one is a little softer. A higher 3D render scale also smooths edges, at a much higher cost. The flat screen keeps your own anti-aliasing."))
        steadyCamera.Checked = settings.VrSteadyCamera
        LauncherLayout.Field(section, "Camera", steadyCamera)
        section.Controls.Add(Info("SteadyCameraNote", "", "F1 2020 moves its onboard cameras by itself with G-forces, cornering, speed, kerbs, bumps and hits. In the headset your own head moves the view, so VR sessions turn this off for the whole session. Normal Launch keeps the game's own camera."))
        lighterReflections.Checked = settings.LighterReflections
        LauncherLayout.Field(section, "Reflections", lighterReflections)
        section.Controls.Add(Info("LighterReflectionsNote", "", "The car's reflections update one side per frame at half resolution, and the mirrors drop crowd, particles and extra detail. Mirrors and reflections are the most expensive part of each frame in 3D; in 3D both mirrors always update every frame, as taking turns made them flicker between the eyes."))
        sharedOncePerPair.Checked = settings.SharedOncePerPair
        LauncherLayout.Field(section, "Shared work", sharedOncePerPair)
        section.Controls.Add(Info("SharedOncePerPairNote", "", "Each stereo pair is two game frames. With this on, the mirrors and car reflections are drawn on one of them and the other eye reuses them (5 ms old). Shadows are always drawn for each eye."))
        frameGeneration.Checked = settings.FrameGeneration
        LauncherLayout.Field(section, "Frame rate", frameGeneration)
        section.Controls.Add(Info("FrameGenerationNote", "", "The game renders half the headset's frame rate in 3D (45 stereo pairs a second at 90 Hz), and F12020VR makes the frame between each two pairs itself: the last pair moved to your head's new position with its depth, the track carried on as the car moved, the cockpit kept with the car. It roughly halves the GPU and CPU work per second for no added delay; fast-moving cars and edges can show small artefacts. The headset's strip shows the pairs as 45/90 x2. Built into F12020VR, no other program needed."))
    End Sub

    ' Graphics > VR screen: the flat screen in the headset (menus, loading screens, the Toggle VR key's view).
    Private Sub BuildVrScreen(body As Control)
        Dim section = LauncherLayout.Section(body, "VR screen")
        For Each item In LauncherSettings.VrWindowSizes
            windowChoice.Items.Add(item.Width & " × " & item.Height)
        Next
        windowChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrWindowSizes, (settings.VrWindowWidth, settings.VrWindowHeight)))
        LauncherLayout.StyleChoice(windowChoice, Me)
        LauncherLayout.Field(section, "Game window", windowChoice)
        section.Controls.Add(Info("VrWindowNote", "", "On the flat virtual screen F1 2020 runs in a window of this size. Your display settings come back when the game closes."))
        Dim distanceLabels = Enumerable.Range(LauncherSettings.MinScreenDistanceCm \ 50, (LauncherSettings.MaxScreenDistanceCm - LauncherSettings.MinScreenDistanceCm) \ 50 + 1).
            Select(Function(halves) (halves / 2.0).ToString("0.#", Globalization.CultureInfo.CurrentCulture) & " m").ToArray()
        screenDistance = New ValueSlider("VrScreenDistance", LauncherSettings.MinScreenDistanceCm \ 50, LauncherSettings.MaxScreenDistanceCm \ 50, ScreenDistanceStep(settings), valueLabels:=distanceLabels, recommendedValue:=6)
        LauncherLayout.Field(section, "Distance", screenDistance)
        Dim sizeLabels = Enumerable.Range(LauncherSettings.MinScreenSize \ 10, (LauncherSettings.MaxScreenSize - LauncherSettings.MinScreenSize) \ 10 + 1).
            Select(Function(tens) (tens * 10).ToString(Globalization.CultureInfo.CurrentCulture) & " %").ToArray()
        screenSize = New ValueSlider("VrScreenSize", LauncherSettings.MinScreenSize \ 10, LauncherSettings.MaxScreenSize \ 10, ScreenSizeStep(settings), valueLabels:=sizeLabels, recommendedValue:=10)
        LauncherLayout.Field(section, "Size", screenSize)
        section.Controls.Add(Info("VrScreenNote", "", "Where the virtual screen with menus, loading screens and the Toggle VR view appears in front of your seat: 1.5 to 6 m away, 3 m by default. Size 100 % makes it as wide as it is far away (about 53°), so it keeps its size at any distance; 200 % fills about 90° of your view."))
    End Sub

    Private Shared Function ScreenDistanceStep(value As LauncherSettings) As Integer
        Return Math.Clamp(value.VrScreenDistanceCm \ 50, LauncherSettings.MinScreenDistanceCm \ 50, LauncherSettings.MaxScreenDistanceCm \ 50)
    End Function

    Private Shared Function ScreenSizeStep(value As LauncherSettings) As Integer
        Return Math.Clamp(value.VrScreenSize \ 10, LauncherSettings.MinScreenSize \ 10, LauncherSettings.MaxScreenSize \ 10)
    End Function

    ' Graphics > Quality settings (DIRT3VR's VR quality): F1 2020's own options for VR sessions only. The graphics file
    ' is journaled and put back after the session; options left on Game setting keep the game's own. The preset picker
    ' goes to Graphics preset.
    Private Sub BuildQuality(body As Control)
        Dim section = LauncherLayout.Section(body, "Quality settings")
        section.Controls.Add(Info("VrQualityNote", "", "F1 2020's own graphics options, for VR sessions only: Game setting keeps what you set in the game, shown beside it. The presets (Graphics preset) are F12020VR's, from VR Ultra to VR Potato; in 3D each headset frame is two game frames, so mirrors, car reflections and crowd cost twice. Your settings come back when the game closes."))
        vrQuality = New QualityChoices(section, Me, "VrQuality")
        vrQuality.Values = settings.VrGraphicsQuality
        vrQuality.ShowGame(GraphicsCatalog.Current.ReadGame(context))
        ' The preset row leads Graphics preset, above Undo preset.
        Dim presetRow = section.Controls.OfType(Of SettingRow)().First()
        presetSection.Controls.Add(presetRow)
        presetSection.Controls.SetChildIndex(presetRow, 1)
        AddHandler vrQuality.PresetApplying, Sub()
                                                 qualityBefore = vrQuality.Values : qualityUndo.Enabled = True
                                             End Sub
        AddHandler qualityUndo.Click, Sub()
                                          If qualityBefore Is Nothing Then Return
                                          vrQuality.Values = qualityBefore : qualityBefore = Nothing : qualityUndo.Enabled = False
                                          notice.Text = "The VR quality options are back to how they were before the preset."
                                      End Sub
    End Sub

    ' Graphics > Desktop: a normal Launch's display and anti-aliasing (DesktopGraphics.vb).
    Private Sub BuildDesktop(body As Control)
        Dim section = LauncherLayout.Section(body, "Desktop")
        For Each item In DesktopGraphics.DisplayModes
            desktopMode.Items.Add(item.Label)
        Next
        desktopResolutions.Add("game") : desktopResolution.Items.Add("Game setting")
        Dim screen = System.Windows.Forms.Screen.PrimaryScreen.Bounds.Size
        Dim sizes = DesktopGraphics.Resolutions.Where(Function(r) r.Width <= screen.Width AndAlso r.Height <= screen.Height).ToList()
        If Not sizes.Contains((screen.Width, screen.Height)) Then sizes.Add((screen.Width, screen.Height))
        For Each item In sizes.OrderBy(Function(r) r.Width * r.Height)
            desktopResolutions.Add(item.Width & "x" & item.Height)
            desktopResolution.Items.Add(item.Width & " × " & item.Height & If(item.Width = screen.Width AndAlso item.Height = screen.Height, " (this monitor)", ""))
        Next
        For Each item In DesktopGraphics.VSyncModes
            desktopVSync.Items.Add(item.Label)
        Next
        For Each item In DesktopGraphics.AntiAliasingModes
            desktopAntiAliasing.Items.Add(item.Label)
        Next
        For Each box In {desktopMode, desktopResolution, desktopVSync, desktopAntiAliasing}
            LauncherLayout.StyleChoice(box, Me)
        Next
        LauncherLayout.Field(section, "Display mode", desktopMode)
        LauncherLayout.Field(section, "Resolution", desktopResolution)
        LauncherLayout.Field(section, "VSync", desktopVSync)
        LauncherLayout.Field(section, "Anti-aliasing", desktopAntiAliasing)
        ShowDesktop(settings)
        section.Controls.Add(Info("DesktopNote", "For Launch on the monitor. VR sessions use the settings above.", "For Launch on the monitor: F1 2020 starts with these instead of its own graphics settings, which come back when the game closes. Game setting keeps what you set in the game. VR sessions use the VR settings above. FidelityFX is AMD's contrast adaptive sharpening (CAS) on top of TAA, for any graphics card: upscaling renders at 80 % of the resolution up to 1080p, 75 % above and 67 % at 4K, then sharpens the picture back up. F1 2020 has no FSR."))
    End Sub

    ' Graphics > Desktop quality: F1 2020's own options for a normal Launch (the same catalog as VR quality).
    Private Sub BuildDesktopQuality(body As Control)
        Dim section = LauncherLayout.Section(body, "Desktop quality")
        section.Controls.Add(Info("DesktopQualityNote", "", "F1 2020's own graphics options for Launch on the monitor. Game setting keeps what you set in the game, shown beside it; your settings come back when the game closes."))
        desktopQuality = New QualityChoices(section, Me, "DesktopQuality")
        ' The presets are F12020VR's VR presets; for the monitor each option is chosen on its own.
        Dim presetRow = section.Controls.OfType(Of SettingRow)().First()
        section.Controls.Remove(presetRow)
        desktopQuality.Values = settings.DesktopGraphicsQuality
        desktopQuality.ShowGame(GraphicsCatalog.Current.ReadGame(context))
    End Sub

    Private Sub ShowDesktop(value As LauncherSettings)
        desktopMode.SelectedIndex = Math.Max(0, Array.FindIndex(DesktopGraphics.DisplayModes, Function(m) m.Id = value.DesktopDisplayMode))
        Dim resolution = desktopResolutions.IndexOf(value.DesktopResolution)
        If resolution < 0 AndAlso value.DesktopResolution <> "game" Then
            desktopResolutions.Add(value.DesktopResolution) : desktopResolution.Items.Add(value.DesktopResolution.Replace("x", " × "))
            resolution = desktopResolutions.Count - 1
        End If
        desktopResolution.SelectedIndex = Math.Max(0, resolution)
        desktopVSync.SelectedIndex = Math.Max(0, Array.FindIndex(DesktopGraphics.VSyncModes, Function(m) m.Id = value.DesktopVSync))
        desktopAntiAliasing.SelectedIndex = Math.Max(0, Array.FindIndex(DesktopGraphics.AntiAliasingModes, Function(m) m.Id = value.DesktopAntiAliasing))
    End Sub

    Private Sub UpdateLastSession()
        Dim last = LastVrSession.Load(context)
        lastSession.Text = If(last Is Nothing, "No measured 3D session yet. After you drive in 3D, its frame rate and what held it back appear here.", last.Describe())
    End Sub

    ' Applied to the controls with Undo; nothing is saved.
    Private Sub RecommendGraphics()
        Dim result As GraphicsRecommendation.Result
        Try
            ReadSettings()
            result = GraphicsRecommendation.Recommend(LastVrSession.Load(context), settings,
                                                      GraphicsCatalog.Current.Effective(GraphicsCatalog.Current.ReadGame(context), settings.VrGraphicsQuality))
        Catch ex As IOException
            notice.Text = "No recommendation: " & ex.Message
            Return
        End Try
        UpdateLastSession()
        If Not result.Applies Then notice.Text = result.Reason : Return
        recommendUndo = (LauncherSettings.VrRenderScales(Math.Max(0, scaleChoice.SelectedIndex)), lighterReflections.Checked, vrQuality.Values)
        undoRecommend.Enabled = True
        scaleChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrRenderScales, result.Scale))
        lighterReflections.Checked = result.LighterReflections
        vrQuality.Values = result.Quality
        notice.Text = result.Reason & " Save settings or Launch VR to keep it, or choose Undo."
    End Sub

    Private Sub UndoRecommendation()
        If Not recommendUndo.HasValue Then Return
        scaleChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrRenderScales, recommendUndo.Value.Scale))
        lighterReflections.Checked = recommendUndo.Value.Lighter
        vrQuality.Values = recommendUndo.Value.Quality
        recommendUndo = Nothing : undoRecommend.Enabled = False
        notice.Text = "The render scale, Lighter reflections and VR quality are back to how they were before the recommendation."
    End Sub

    ' Graphics > VR HUD: the HUD panel in 3D (src/hud_placement.h): distance in 5 cm steps, size in 5 % steps, offsets in cm.
    Private Sub BuildHud(body As Control)
        Dim section = LauncherLayout.Section(body, "VR HUD")
        hudFollow.Checked = settings.HudFollow
        LauncherLayout.Field(section, "Placement", hudFollow)
        hudDistance = New ValueSlider("HudDistance", 3, 400, Math.Clamp(settings.HudDistanceCm \ 5, 3, 400), " m", 20D)
        LauncherLayout.Field(section, "Distance", hudDistance)
        hudSize = New ValueSlider("HudSize", 2, 40, Math.Clamp(settings.HudSize \ 5, 2, 40), " %", 0.2D)
        LauncherLayout.Field(section, "Size", hudSize)
        hudUp = New ValueSlider("HudUp", -100, 60, Math.Clamp(settings.HudUp, -100, 60), " cm")
        LauncherLayout.Field(section, "Height", hudUp)
        hudRight = New ValueSlider("HudRight", -100, 100, Math.Clamp(settings.HudRight, -100, 100), " cm")
        LauncherLayout.Field(section, "Sideways", hudRight)
        section.Controls.Add(Info("HudNote", "", "In 3D the game's HUD is shown on its own panel. Size 100 % makes the panel as wide as it is far away, so it keeps its size at any distance. The seat and HUD menu (Tab in 3D) moves it live."))
    End Sub

    ' Controls > Seat > Seat position (src/vr_menu.h): 5 mm steps, within 50 cm; the in-game menu (Tab in 3D) moves it live.
    Private Sub BuildSeat(body As Control)
        Dim section = LauncherLayout.Section(body, "Seat position")
        Dim limit = LauncherSettings.SeatLimitMm \ 5
        seatUp = New ValueSlider("SeatUp", -limit, limit, Math.Clamp(settings.SeatUpMm \ 5, -limit, limit), " cm", 2D)
        LauncherLayout.Field(section, "Height", seatUp)
        seatForward = New ValueSlider("SeatForward", -limit, limit, Math.Clamp(settings.SeatForwardMm \ 5, -limit, limit), " cm", 2D)
        LauncherLayout.Field(section, "Forward", seatForward)
        seatRight = New ValueSlider("SeatRight", -limit, limit, Math.Clamp(settings.SeatRightMm \ 5, -limit, limit), " cm", 2D)
        LauncherLayout.Field(section, "Sideways", seatRight)
        section.Controls.Add(Info("SeatNote", "Tab in 3D opens the seat and HUD menu to change these live.", "Moves your head in the car from where the headset was recentered. In 3D, Tab or the left-stick click opens the seat and HUD menu: arrows or the D-pad move the seat (with Shift or X held: sideways), H or Y goes to the next page, Enter or A saves. Wheel buttons for the menu are below."))
    End Sub

    ' A key for the Controls tab's recenter or Toggle VR key button while it waits for one; otherwise F1 opens Help.
    Protected Overrides Function ProcessCmdKey(ByRef msg As Message, keyData As Keys) As Boolean
        If controlsTab IsNot Nothing AndAlso controlsTab.CaptureKey(keyData) Then Return True
        If keyData = Keys.F1 Then ShowAbout() : Return True
        Return MyBase.ProcessCmdKey(msg, keyData)
    End Function

    ' The Controls tab, for the launcher tests.
    Public ReadOnly Property ControlsPage As ControlsTab
        Get
            Return controlsTab
        End Get
    End Property

    ' The in-game menu's saved seat and HUD (seat.txt, hud.txt) into these settings and the controls showing them.
    Private Sub ImportMenu()
        Try
            If Not settings.ImportMenuFiles(context) Then Return
            settings.Save(context)
            quietChanges = True
            Try
                hudFollow.Checked = settings.HudFollow
                hudDistance.Value = Math.Clamp(settings.HudDistanceCm \ 5, 3, 400) : hudSize.Value = Math.Clamp(settings.HudSize \ 5, 2, 40)
                hudUp.Value = Math.Clamp(settings.HudUp, -100, 60) : hudRight.Value = Math.Clamp(settings.HudRight, -100, 100)
                Dim limit = LauncherSettings.SeatLimitMm \ 5
                seatUp.Value = Math.Clamp(settings.SeatUpMm \ 5, -limit, limit) : seatForward.Value = Math.Clamp(settings.SeatForwardMm \ 5, -limit, limit)
                seatRight.Value = Math.Clamp(settings.SeatRightMm \ 5, -limit, limit)
            Finally
                quietChanges = False
            End Try
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            notice.Text = ex.Message
        End Try
    End Sub

    ' Settings > Paths and runtime.
    Private Sub BuildPaths(body As Control)
        Dim section = LauncherLayout.Section(body, "Paths and runtime")
        Dim gameRow As New FlowLayoutPanel With {.AutoSize = True, .WrapContents = True, .Margin = New Padding(0)}
        gameRow.Controls.AddRange({New Label With {.Text = context.GameRoot, .AutoSize = True, .Name = "GameFolder", .UseMnemonic = False, .Anchor = AnchorStyles.Left}, chooseGame})
        LauncherLayout.Field(section, "Game folder", gameRow)
        AddHandler chooseGame.Click, Sub() ChooseGameFolder()
        LauncherLayout.Field(section, "Executable", New Label With {.Text = InstallContext.Dx12ExecutableName & " (DirectX 12), for play and VR.", .AutoSize = True, .Name = "GameExecutable"})
        For Each mode In RuntimeModes
            runtimeChoice.Items.Add(If(mode = "system", VrRuntime.SystemName, If(mode = "other", VrRuntime.OtherName, VrRuntime.Label(mode))))
        Next
        runtimeChoice.SelectedIndex = Math.Max(0, Array.IndexOf(RuntimeModes, settings.RuntimeMode))
        LauncherLayout.StyleChoice(runtimeChoice, Me)
        LauncherLayout.Field(section, "OpenXR runtime", runtimeChoice)
        steamManifest = settings.SteamRuntimeManifest : vdxrManifest = settings.VdxrRuntimeManifest : otherManifest = settings.OtherRuntimeManifest
        Dim fileRow As New FlowLayoutPanel With {.AutoSize = True, .WrapContents = True, .Margin = New Padding(0)}
        fileRow.Controls.AddRange({runtimeFile, runtimeBrowse})
        LauncherLayout.Field(section, "Runtime file", fileRow)
        AddHandler runtimeBrowse.Click, Sub() BrowseRuntime()
        AddHandler runtimeChoice.SelectedIndexChanged, Sub()
                                                           ShowRuntimeFile()
                                                           ' Other OpenXR runtime has nothing to find on its own: ask for its file straight away.
                                                           If windowReady AndAlso Not quietChanges AndAlso SelectedRuntimeMode() = "other" AndAlso otherManifest = "" Then BrowseRuntime()
                                                       End Sub
        ShowRuntimeFile()
        section.Controls.Add(Info("RuntimeNote", "", "VDXR connects through Virtual Desktop; SteamVR needs SteamVR running with the headset connected. The system default follows whichever OpenXR runtime your headset software made active. " &
                                  "Other OpenXR runtime: for a headset with its own OpenXR runtime, browse to that runtime's .json file; F1 2020 is 64-bit, so the runtime must be too. Check runtime and headset tells whether it works. Only VDXR, SteamVR and xr-sim have been tried with F12020VR so far."))
    End Sub

    Private Function SelectedRuntimeMode() As String
        Return RuntimeModes(Math.Max(0, runtimeChoice.SelectedIndex))
    End Function

    ' The file the chosen runtime uses: the PC's active runtime for the system default, the one found or chosen for VDXR
    ' and SteamVR, the chosen .json for Other.
    Private Sub ShowRuntimeFile()
        Dim mode = SelectedRuntimeMode()
        runtimeBrowse.Enabled = mode <> "system"
        Select Case mode
            Case "system" : runtimeFile.Text = "The PC's active OpenXR runtime (set by your headset software)."
            Case "steamvr" : runtimeFile.Text = If(steamManifest <> "", steamManifest, If(Discovery.SteamRuntime(), "SteamVR's steamxr_win64.json was not found."))
            Case "vdxr" : runtimeFile.Text = If(vdxrManifest <> "", vdxrManifest, If(Discovery.VdxrRuntime(), "VDXR's virtualdesktop-openxr.json was not found."))
            Case Else : runtimeFile.Text = If(otherManifest <> "", otherManifest, "No file chosen: Browse… to the runtime's .json.")
        End Select
        If runtimeFile.Text = "" Then runtimeFile.Text = "Not found: Browse… to the runtime's .json."
    End Sub

    ' Settings > Paths and runtime > Choose game folder… (DIRT3VR's and GAS's): another F1 2020 folder, checked at once.
    ' The window then opens again for that folder, with its own settings and sessions; F12020VR remembers the choice.
    Public ReadOnly Property SwitchToGameFolder As String

    ' The folder picker (the tests answer it instead).
    <System.ComponentModel.Browsable(False), System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)>
    Public Property PickGameFolder As Func(Of String, String) = Function(current)
                                                                  Using picker As New FolderBrowserDialog With {.Description = "Choose the F1 2020 folder (the one with F1_2020_dx12.exe)", .UseDescriptionForTitle = True,
                                                                                                                .InitialDirectory = If(Directory.Exists(current), current, "")}
                                                                      Return If(picker.ShowDialog(Me) = DialogResult.OK, picker.SelectedPath, Nothing)
                                                                  End Using
                                                              End Function

    Private Sub ChooseGameFolder()
        If busy OrElse SessionActive Then Return
        If InstallContext.GameRunning() Then notice.Text = "Close F1 2020 before choosing another game folder." : Return
        If files.Pending OrElse SteamVrTheater.Pending(context) Then notice.Text = "Restore original files first: this folder still has a VR session's changes." : Return
        Dim chosen = PickGameFolder(context.GameRoot)
        If String.IsNullOrWhiteSpace(chosen) Then Return
        Dim problem = InstallContext.FolderProblem(chosen)
        If problem <> "" Then notice.Text = "That folder can't be used: " & problem : Return
        Dim folder = New InstallContext(chosen).GameRoot
        If String.Equals(folder, context.GameRoot, StringComparison.OrdinalIgnoreCase) Then notice.Text = "F12020VR already uses that folder." : Return
        If HasUnsavedSettings() AndAlso Not ConfirmPrompt("Unsaved launcher settings", "Each game folder keeps its own launcher settings. Switch without saving the changes made here? Choose Cancel to keep them.") Then Return
        Try
            Discovery.ChooseGameFolder(folder)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            notice.Text = "The choice couldn't be saved: " & ex.Message : Return
        End Try
        _SwitchToGameFolder = folder
        Close()
    End Sub

    ' Picks the chosen runtime's manifest and checks it at once (a 64-bit library, the expected file for VDXR and SteamVR).
    Private Sub BrowseRuntime()
        Dim mode = SelectedRuntimeMode()
        If mode = "system" Then Return
        Dim expected = If(mode = "steamvr", "steamxr_win64.json", If(mode = "vdxr", "virtualdesktop-openxr.json", ""))
        Using picker As New OpenFileDialog With {.Title = "Choose the OpenXR runtime's .json file", .CheckFileExists = True,
                                                 .Filter = If(expected = "", "OpenXR runtime manifest (*.json)|*.json", VrRuntime.Label(mode) & " runtime (" & expected & ")|" & expected), .FileName = expected}
            Dim current = If(mode = "steamvr", steamManifest, If(mode = "vdxr", vdxrManifest, otherManifest))
            If current <> "" AndAlso Directory.Exists(Path.GetDirectoryName(current)) Then picker.InitialDirectory = Path.GetDirectoryName(current)
            If picker.ShowDialog(Me) <> DialogResult.OK Then Return
            Try
                Dim chosen = If(mode = "other", VrRuntime.Resolve("other", "", otherManifest:=picker.FileName), If(mode = "steamvr", VrRuntime.Resolve("steamvr", picker.FileName), VrRuntime.Resolve("vdxr", "", vdxrManifest:=picker.FileName)))
                Select Case mode
                    Case "steamvr" : steamManifest = chosen.ManifestPath
                    Case "vdxr" : vdxrManifest = chosen.ManifestPath
                    Case Else : otherManifest = chosen.ManifestPath
                End Select
                ShowRuntimeFile()
                notice.Text = "Runtime file chosen: " & chosen.Name & ". Check runtime and headset tells whether it works; Save settings or Launch VR keeps it."
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is System.Text.Json.JsonException OrElse TypeOf ex Is KeyNotFoundException OrElse TypeOf ex Is InvalidOperationException
                notice.Text = "That file can't be used: " & ex.Message
            End Try
        End Using
    End Sub

    ' Settings > Headset check: the runtime's headset and the per-eye size a 3D session would render.
    Private Sub BuildHeadsetCheck(body As Control)
        Dim section = LauncherLayout.Section(body, "Headset check")
        LauncherLayout.Field(section, "Headset", runtimeCheck)
        section.Controls.Add(Info("HeadsetCheckNote", "", "Starts the chosen OpenXR runtime briefly, without the game, and reports the headset and the per-eye resolution a 3D session renders at the current render scale."))
    End Sub

    ' Settings > VR compatibility: OpenXR add-ons (API layers) turned off for F1 2020 (VrLayerForms.vb).
    Private Sub BuildCompatibility(body As Control)
        Dim section = LauncherLayout.Section(body, "VR compatibility")
        Dim manage As New Button With {.Name = "ManageLayerBypasses", .Text = "OpenXR add-ons…", .AutoSize = True}
        AddHandler manage.Click, Sub()
                                     Using dialog As New VrCompatibilityForm(context)
                                         dialog.ShowDialog(Me)
                                     End Using
                                 End Sub
        LauncherLayout.Field(section, "Add-ons", manage)
        section.Controls.Add(Info("CompatibilityNote", "", "An OpenXR add-on that stops VR from starting can be turned off for F1 2020 only, when Launch VR offers it; here you see those and can turn them back on."))
    End Sub

    ' Settings > Diagnostics > FPS, GPU + CPU usage (GRID Autosport VR's performance display with a CPU figure, src/performance_display.h).
    Public Const PerformanceDisplayHelp As String = "Shows the frame rate the headset gets (pairs of eyes each second, against its refresh rate), the graphics card's load (its busiest engine, other programs included) and the processor's load on a small strip in 3D, below your view or below the HUD's place. CPU is the game's busiest thread on its core, or all cores together (other programs included) when that is higher: near 100 % the processor holds the frame rate back. It often reads higher than Task Manager, which spreads the game's load over all cores. The frame rate turns amber below 95 % of the headset's. N/A means not known yet. Applies to the next VR launch."

    Private Sub BuildDiagnostics(body As Control)
        Dim section = LauncherLayout.Section(body, "Diagnostics")
        diagnostics.Checked = settings.DiagnosticLogging
        LauncherLayout.Field(section, "Logging", diagnostics)
        section.Controls.Add(Info("DiagnosticsNote", "Leave off unless you report a problem.", "Writes the renderer's detailed log into each session's folder (Open logs). Leave it off unless you report a problem."))
        performanceDisplay.Items.AddRange({"Off", "Below your view", "Below the HUD"})
        performanceDisplay.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.PerformanceDisplays, settings.PerformanceDisplay))
        LauncherLayout.StyleChoice(performanceDisplay, Me)
        LauncherLayout.Field(section, "FPS, GPU + CPU usage", performanceDisplay)
        section.Controls.Add(Info("PerformanceDisplayNote", "", PerformanceDisplayHelp))
        LauncherLayout.Field(section, "Old files", cleanUpButton)
        section.Controls.Add(Info("CleanUpNote", "", "Lists what F12020VR made and no longer needs: session logs older than the newest five, installed update downloads, logs of an F1 2020 folder that is gone, and a proxy or preset a crashed session left in the game folder. The ticked ones move to the Recycle Bin. Settings, profiles, driving controls and F1 2020's own files are never listed. Old logs also go by themselves after 30 days."))
    End Sub

    ' Settings > Diagnostics > Clean up (Cleanup.vb): listed, ticked, then moved to the Recycle Bin. Public for the tests.
    Public Async Function CleanUpAsync() As Task
        If busy OrElse SessionActive Then Return
        busy = True : RefreshState()
        Try
            notice.Text = "Looking for old files…"
            Dim plan = Await Task.Run(Function() Cleanup.Plan(context))
            notice.Text = ""
            Dim chosen = CleanupForm.Choose(Me, plan)
            If chosen Is Nothing Then Return
            If chosen.Count = 0 Then
                notice.Text = "Nothing was ticked, so nothing moved."
                Return
            End If
            Dim result = Await Task.Run(Function() Cleanup.Run(context, chosen))
            notice.Text = "Moved " & result.Moved.ToString(Globalization.CultureInfo.CurrentCulture) & If(result.Moved = 1, " item", " items") & ", " & Cleanup.FormatBytes(result.Bytes) & ", to the Recycle Bin." &
                          If(result.Problems.Count > 0, " Left in place: " & String.Join(" ", result.Problems.Take(3)), "")
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            notice.Text = "Clean up stopped: " & ex.Message
        Finally
            busy = False : RefreshState()
        End Try
    End Function

    ' Settings > Launcher preferences: Modern interface (GRID Autosport VR's pill switch), applied at once.
    Private Sub BuildPreferences(body As Control)
        Dim section = LauncherLayout.Section(body, "Launcher preferences")
        modernInterface.Checked = settings.ModernInterface
        LauncherLayout.Field(section, "Modern interface", modernInterface)
        AddHandler modernInterface.CheckedChanged, Sub()
                                                       LauncherAppearance.Modern = modernInterface.Checked
                                                       LauncherAppearance.Apply(Me)
                                                   End Sub
        tutorial.Checked = settings.Tutorial
        LauncherLayout.Field(section, "Tutorial", tutorial)
        AddHandler tutorial.CheckedChanged, Sub() TutorialNote.Apply(Me, tutorial.Checked)
        section.Controls.Add(Info("TutorialNote", "Shows the full explanation under every option.", "On: every option has its full explanation beneath it. Off: one short line at most, for a tidier launcher. Help (? or F1) has the full instructions either way."))
        section.Controls.Add(Info("ModernInterfaceNote", "", "Modern uses F12020VR's colours and follows Windows' light or dark mode; Classic uses Windows' own controls. High contrast always uses Windows' colours."))
        Dim defaults As New Button With {.Name = "LauncherDefaults", .Text = "Restore launcher defaults…", .AutoSize = True}
        AddHandler defaults.Click, Sub() RestoreDefaults()
        LauncherLayout.Field(section, "Defaults", defaults)
        section.Controls.Add(Info("LauncherDefaultsNote", "", "Resets every launcher choice on all tabs to its default. The VR runtime locations and your seat position are kept. Game files, settings profiles and saves are not changed, and nothing is saved until Save settings or Launch VR."))
    End Sub

    ' Settings > Settings profiles (DIRT3VR): named presets of the portable choices (SettingsProfiles.vb).
    Private Sub BuildProfiles(body As Control)
        Dim section = LauncherLayout.Section(body, "Settings profiles")
        section.Controls.Add(New SettingsProfilePanel(context, AddressOf CurrentSettings, Function(profile) LoadSettingsProfile(profile, AddressOf ConfirmReplaceSettings)))
    End Sub

    ' The controls as settings, without saving them.
    Private Function CurrentSettings() As LauncherSettings
        ReadSettings()
        Return LauncherDefaults.Copy(settings)
    End Function

    Private Sub RememberSavedSettings()
        Try
            savedSettings = System.Text.Json.JsonSerializer.Serialize(CurrentSettings())
        Catch ex As IOException
            savedSettings = Nothing
        End Try
    End Sub

    Public Function HasUnsavedSettings() As Boolean
        Try
            Return savedSettings IsNot Nothing AndAlso savedSettings <> System.Text.Json.JsonSerializer.Serialize(CurrentSettings())
        Catch ex As IOException
            Return True
        End Try
    End Function

    Private Function ConfirmReplaceSettings() As Boolean
        Return ConfirmPrompt("Unsaved launcher settings", "Replace the unsaved changes in the launcher? Choose Cancel to keep them; you can save them as a profile first.")
    End Function

    ' Asks before replacing the controls (public so the launcher tests can answer it).
    <System.ComponentModel.Browsable(False), System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)>
    Public Property ConfirmPrompt As Func(Of String, String, Boolean) = Function(caption, body) MessageBox.Show(Me, body, caption, MessageBoxButtons.OKCancel, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) = DialogResult.OK

    ' Restore launcher defaults: like loading a profile, this changes the controls only; Save settings or Launch VR
    ' keeps the result.
    Public Function RestoreDefaults() As Boolean
        Dim current As LauncherSettings
        Try
            current = CurrentSettings()
        Catch ex As IOException
            notice.Text = ex.Message
            Return False
        End Try
        Dim replacement = LauncherDefaults.All(current)
        If System.Text.Json.JsonSerializer.Serialize(replacement) = System.Text.Json.JsonSerializer.Serialize(current) Then
            notice.Text = "The launcher's choices already use their defaults."
            Return False
        End If
        Dim question = "Reset every launcher choice to its default: 3D, graphics and quality, the VR screen and HUD, the recenter and Toggle VR keys, the controller button, appearance and logging? The VR runtime locations and your seat position are kept." &
                       If(HasUnsavedSettings(), " Your unsaved changes in the launcher are replaced.", "") &
                       " Nothing is saved until you choose Save settings or Launch VR; game files and settings profiles are not changed."
        If Not ConfirmPrompt("Restore launcher defaults", question) Then Return False
        ShowSettings(replacement)
        RefreshState()
        notice.Text = "Launcher defaults restored. Use Save settings or Launch VR to keep them."
        Return True
    End Function

    Public Function LoadSettingsProfile(profile As SettingsProfile, confirmReplace As Func(Of Boolean)) As Boolean
        profile.Validate()
        Dim current = CurrentSettings()
        Dim replacement = profile.Settings.ApplyTo(current)
        If HasUnsavedSettings() AndAlso System.Text.Json.JsonSerializer.Serialize(replacement) <> System.Text.Json.JsonSerializer.Serialize(current) AndAlso Not confirmReplace() Then Return False
        ShowSettings(replacement)
        RefreshState()
        notice.Text = "Loaded profile: " & profile.Name & ". Use Save settings or Launch VR to keep these choices."
        Return True
    End Function

    ' A whole set of settings into the controls (a loaded profile, the defaults); nothing is saved.
    Private Sub ShowSettings(value As LauncherSettings)
        steamManifest = value.SteamRuntimeManifest : vdxrManifest = value.VdxrRuntimeManifest : otherManifest = value.OtherRuntimeManifest
        ' A profile's Other runtime without a file here asks at Launch VR, not while the profile loads.
        Dim wasQuiet = quietChanges : quietChanges = True
        Try
            runtimeChoice.SelectedIndex = Math.Max(0, Array.IndexOf(RuntimeModes, value.RuntimeMode))
        Finally
            quietChanges = wasQuiet
        End Try
        ShowRuntimeFile()
        windowChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrWindowSizes, (value.VrWindowWidth, value.VrWindowHeight)))
        screenDistance.Value = ScreenDistanceStep(value) : screenSize.Value = ScreenSizeStep(value)
        stereo.Checked = value.VrStereo : vr3dCarViews.Checked = value.Vr3dCarViews : vr3dCinematic.Checked = value.Vr3dCinematic
        steadyCamera.Checked = value.VrSteadyCamera : skipVideos.Checked = value.SkipIntroVideos
        lighterReflections.Checked = value.LighterReflections : sharedOncePerPair.Checked = value.SharedOncePerPair
        frameGeneration.Checked = value.FrameGeneration
        upscale.Checked = value.VrUpscale
        antiAliasingChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrAntiAliasingModes, value.VrAntiAliasing))
        dlssModeChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrDlssModes, value.VrDlssMode))
        dlssSharpness.Value = Math.Clamp(value.VrDlssSharpness \ 10, 0, 10)
        Dim scaleIndex = Array.IndexOf(LauncherSettings.VrRenderScales, value.VrRenderScale)
        scaleChoice.SelectedIndex = If(scaleIndex >= 0, scaleIndex, Array.IndexOf(LauncherSettings.VrRenderScales, 100))
        helmetView.Checked = value.VrHelmetView
        fieldOfView.Minimum = LauncherSettings.MinimumFieldOfView(value.VrHelmetView)
        fieldOfView.Value = Math.Clamp(value.VrFieldOfView, fieldOfView.Minimum, 100)
        helmetView.Enabled = helmetView.Checked OrElse fieldOfView.Value < 100
        vrQuality.Values = value.VrGraphicsQuality
        hudFollow.Checked = value.HudFollow
        hudDistance.Value = Math.Clamp(value.HudDistanceCm \ 5, 3, 400) : hudSize.Value = Math.Clamp(value.HudSize \ 5, 2, 40)
        hudUp.Value = Math.Clamp(value.HudUp, -100, 60) : hudRight.Value = Math.Clamp(value.HudRight, -100, 100)
        Dim limit = LauncherSettings.SeatLimitMm \ 5
        seatUp.Value = Math.Clamp(value.SeatUpMm \ 5, -limit, limit) : seatForward.Value = Math.Clamp(value.SeatForwardMm \ 5, -limit, limit)
        seatRight.Value = Math.Clamp(value.SeatRightMm \ 5, -limit, limit)
        diagnostics.Checked = value.DiagnosticLogging
        performanceDisplay.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.PerformanceDisplays, value.PerformanceDisplay))
        modernInterface.Checked = value.ModernInterface
        tutorial.Checked = value.Tutorial
        directStart.Show(value)
        directAssists.Show(value)
        ShowDesktop(value)
        desktopQuality.Values = value.DesktopGraphicsQuality
        controlsTab.Show(value)
    End Sub

    ' "Unsaved changes" (GRID Autosport VR) once a setting changes after the window opened, until Save settings or a launch.
    Private Sub WatchForChanges(root As Control)
        For Each child As Control In root.Controls
            If TypeOf child Is RadioButton Then Continue For ' Simple | Advanced is not a setting.
            If TypeOf child Is CheckBox Then
                AddHandler DirectCast(child, CheckBox).CheckedChanged, AddressOf SettingChanged
            ElseIf TypeOf child Is ComboBox Then
                AddHandler DirectCast(child, ComboBox).SelectedIndexChanged, AddressOf SettingChanged
            ElseIf TypeOf child Is ValueSlider Then
                AddHandler DirectCast(child, ValueSlider).ValueChanged, AddressOf SettingChanged
            End If
            WatchForChanges(child)
        Next
    End Sub

    Private Sub SettingChanged(sender As Object, e As EventArgs)
        If windowReady AndAlso Not quietChanges Then notice.Text = "Unsaved changes. Save settings or launch to keep them."
    End Sub

    Private Sub ReadSettings()
        settings.RuntimeMode = RuntimeModes(Math.Max(0, runtimeChoice.SelectedIndex))
        settings.SteamRuntimeManifest = steamManifest : settings.VdxrRuntimeManifest = vdxrManifest : settings.OtherRuntimeManifest = otherManifest
        Dim chosen = LauncherSettings.VrWindowSizes(Math.Max(0, windowChoice.SelectedIndex))
        settings.VrWindowWidth = chosen.Width : settings.VrWindowHeight = chosen.Height
        settings.VrScreenDistanceCm = screenDistance.Value * 50 : settings.VrScreenSize = screenSize.Value * 10
        settings.VrStereo = stereo.Checked
        settings.Vr3dCarViews = vr3dCarViews.Checked : settings.Vr3dCinematic = vr3dCinematic.Checked
        settings.VrSteadyCamera = steadyCamera.Checked
        settings.SkipIntroVideos = skipVideos.Checked
        settings.LighterReflections = lighterReflections.Checked
        settings.SharedOncePerPair = sharedOncePerPair.Checked
        settings.FrameGeneration = frameGeneration.Checked
        settings.VrAntiAliasing = LauncherSettings.VrAntiAliasingModes(Math.Max(0, antiAliasingChoice.SelectedIndex))
        settings.VrDlssMode = LauncherSettings.VrDlssModes(Math.Max(0, dlssModeChoice.SelectedIndex))
        settings.VrDlssSharpness = dlssSharpness.Value * 10
        settings.HudFollow = hudFollow.Checked
        settings.HudDistanceCm = hudDistance.Value * 5 : settings.HudSize = hudSize.Value * 5
        settings.HudUp = hudUp.Value : settings.HudRight = hudRight.Value
        settings.SeatUpMm = seatUp.Value * 5 : settings.SeatForwardMm = seatForward.Value * 5 : settings.SeatRightMm = seatRight.Value * 5
        If scaleChoice.SelectedIndex >= 0 Then settings.VrRenderScale = LauncherSettings.VrRenderScales(scaleChoice.SelectedIndex)
        settings.VrUpscale = upscale.Checked
        settings.VrHelmetView = helmetView.Checked : settings.VrFieldOfView = fieldOfView.Value
        settings.VrGraphicsQuality = vrQuality.Values
        settings.DiagnosticLogging = diagnostics.Checked
        settings.PerformanceDisplay = LauncherSettings.PerformanceDisplays(Math.Max(0, performanceDisplay.SelectedIndex))
        settings.ModernInterface = modernInterface.Checked
        settings.Tutorial = tutorial.Checked
        directStart.Read(settings)
        directAssists.Read(settings)
        settings.DesktopDisplayMode = DesktopGraphics.DisplayModes(Math.Max(0, desktopMode.SelectedIndex)).Id
        settings.DesktopResolution = desktopResolutions(Math.Max(0, desktopResolution.SelectedIndex))
        settings.DesktopVSync = DesktopGraphics.VSyncModes(Math.Max(0, desktopVSync.SelectedIndex)).Id
        settings.DesktopAntiAliasing = DesktopGraphics.AntiAliasingModes(Math.Max(0, desktopAntiAliasing.SelectedIndex)).Id
        settings.DesktopGraphicsQuality = desktopQuality.Values
        controlsTab.Read(settings)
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
                            If(SteamVrTheater.Pending(context), "SteamVR's desktop theater is still off from an earlier VR session. Start SteamVR, then choose Restore original files.",
                               "Supported F1 2020 found (Steam build 6711724). Launch VR shows the race in head-tracked 3D; menus and loading screens appear on a flat screen in front of you.")))
        Catch ex As IOException
            state.Text = ex.Message
        End Try
        Dim idle = Not busy AndAlso Not SessionActive
        desktop.Enabled = valid AndAlso idle AndAlso Not files.Pending
        vr.Enabled = valid AndAlso idle
        recover.Enabled = idle AndAlso (files.Pending OrElse SteamVrTheater.Pending(context))
        cleanUpButton.Enabled = idle
        chooseGame.Enabled = idle
        RefreshSessionButtons()
    End Sub

    ' The running session's status (SessionRequests), or Nothing when none runs.
    Private Function RunningStatus() As SessionStatus
        If Not SessionActive Then Return Nothing
        Dim current = SessionStatus.Read(SessionStatus.PathFor(context))
        If current Is Nothing OrElse (sessionProcess IsNot Nothing AndAlso current.ProcessId <> sessionProcess.Id) Then Return Nothing
        Return If(SessionRequests.Running(current), current, Nothing)
    End Function

    ' While a session runs, Launch VR is End session, with Stop VR beside it for a VR session (DIRT3VR's footer).
    Private Sub RefreshSessionButtons()
        Dim active = SessionActive
        Dim current = RunningStatus()
        vr.Text = If(active, "End session", "Launch VR")
        If active Then vr.Enabled = Not busy AndAlso SessionRequests.CanEnd(current)
        Dim vrOn = SessionRequests.VrState(current)
        stopVrButton.Visible = vrOn.HasValue
        stopVrButton.Enabled = vrOn.GetValueOrDefault() AndAlso Not busy
        stopVrButton.Text = If(vrOn.HasValue AndAlso Not vrOn.Value, "VR stopped", "Stop VR")
        tips.SetToolTip(vr, If(active, "Closes F1 2020 as its own window's close button would. Its original files come back once it has closed.", Nothing))
        tips.SetToolTip(stopVrButton, "Turns the headset off and keeps F1 2020 running on the monitor until it closes.")
        If background IsNot Nothing AndAlso background.Active Then background.UpdateStatus(If(vrOn.HasValue AndAlso Not vrOn.Value, "VR stopped, F1 2020 runs on the monitor", If(active, "F1 2020 is running", "Idle")))
    End Sub

    ' Stop VR: the headset turns off and F1 2020 keeps running on the monitor until it closes.
    Private Sub StopVrKeepPlaying()
        Run(Sub() notice.Text = SessionRequests.StopVr(RunningStatus()))
    End Sub

    ' End session (Launch VR's button while a session runs, or the notification-area icon): F1 2020 closes and the session
    ' process restores the original files.
    Private Sub EndSession()
        Run(Sub() notice.Text = SessionRequests.EndSession(RunningStatus()))
    End Sub

    ' The session ended while the window was in the notification area: quit once the files are back, or show what needs
    ' attention.
    Private Sub FinishBackground(failed As Boolean)
        If IsDisposed OrElse Not background.Active OrElse SessionActive Then Return
        If BackgroundHost.QuitsAfterSession(files.Pending, failed) Then
            background.Finish(notice.Text)
            exitTimer.Start()
        Else
            background.Leave()
        End If
    End Sub

    ' Before Launch and Launch VR (ControllerCheck.vb): a wheel Windows re-registered takes its bindings and buttons, and a
    ' bound controller that isn't connected is named before the game starts without it. Proceed False: the player
    ' cancelled (the notice says so). Note: what to put before the launch's own notice. Public for the launcher tests.
    Public Function CheckControllers(vr As Boolean) As (Proceed As Boolean, Note As String)
        Dim driving = DrivingControls.TryLoad(context)
        Dim drivingUsed = driving IsNot Nothing AndAlso driving.Applies AndAlso (settings.LaunchMode <> "normal" OrElse driving.NormalLaunch)
        Dim bound = If(drivingUsed, ControllerCheck.Bound(driving), Enumerable.Empty(Of ControllerCheck.Device)()).Concat(controlsTab.ButtonDevices(vr)).ToList()
        Dim wheelIds = If(vr, controlsTab.WheelDeviceIds().ToList(), New List(Of String))
        If bound.Count = 0 Then Return (True, "")
        Dim connected = ControllerCheck.ListDevices(context, Handle)
        If connected Is Nothing Then Return (True, "")
        Dim result = ControllerCheck.Resolve(bound, connected, wheelIds, If(drivingUsed, driving.Bindings, Nothing),
                                             Function(devices) ControllerCheck.ReadRests(context, Handle, devices))
        Dim note = ""
        If result.Moves.Count > 0 Then
            Dim moved As New List(Of String)
            If drivingUsed AndAlso ControllerCheck.Apply(driving, result.Moves) Then
                driving.Save(context)
                moved.AddRange(result.Moves.Values.Select(Function(d) d.Name).Where(Function(name) driving.Bindings.Any(Function(b) b.Device = name)))
            End If
            moved.AddRange(controlsTab.Retarget(result.Moves))
            ReadSettings() : settings.Save(context) : RememberSavedSettings()
            If moved.Count > 0 Then note = "Now using " & String.Join(", ", moved.Distinct()) & ": Windows gave it a new identity since it was bound. "
        End If
        If result.Missing.Count = 0 Then Return (True, note)
        Dim names = result.Missing.Distinct(StringComparer.OrdinalIgnoreCase).ToList()
        If Not settings.WarnMissingControllers Then
            Return (True, note & "Not connected: " & String.Join(", ", names) & ". Launching without " & If(names.Count = 1, "it", "them") & "; Controls > Controllers can turn this warning back on. ")
        End If
        Dim answer = ControllerCheck.Ask(Me, names)
        If Not answer.Launch Then
            notice.Text = note & "Launch cancelled. Connect the controller, then launch again."
            Return (False, "")
        End If
        If Not answer.DontAsk Then Return (True, note)
        controlsTab.WarnMissingControllers = False
        ReadSettings() : settings.Save(context) : RememberSavedSettings()
        Return (True, note & "The warning about controllers that aren't connected is off now; Controls > Controllers turns it back on. ")
    End Function

    ' Normal Launch with game changes (ProJict 8f2c8569): the same session process as Launch VR, in desktop mode, so the
    ' game's files come back when it closes, even if this window was closed meanwhile.
    Private Sub LaunchDesktopSession()
        settings.Save(context)
        context.ValidateGame() : context.RequireClosed()
        If SessionActive Then Throw New IOException("A session is already running.")
        Dim check = CheckControllers(False)
        If Not check.Proceed Then Return
        Dim start As New ProcessStartInfo(Environment.ProcessPath) With {.UseShellExecute = False, .CreateNoWindow = True}
        For Each item In {"--launch", "--quiet", "--desktop", "--game", context.GameRoot}
            start.ArgumentList.Add(item)
        Next
        sessionProcess = Process.Start(start)
        If sessionProcess Is Nothing Then Throw New IOException("F1 2020 could not start.")
        monitor = Nothing
        notice.Text = check.Note & "F1 2020 is starting with F12020VR's game changes. Its original files come back when the game closes."
        sessionWatch.Start()
        RefreshState()
    End Sub

    Private Sub LaunchVr()
        ReadSettings() : settings.Save(context) : RememberSavedSettings()
        context.ValidateGame() : context.RequireClosed()
        If SessionActive Then Throw New IOException("A VR session is already running.")
        Dim check = CheckControllers(True)
        If Not check.Proceed Then Return
        Dim wheelNote = controlsTab.Commit()
        Dim start As New ProcessStartInfo(Environment.ProcessPath) With {.UseShellExecute = False}
        ' --confirm-addons: the session process asks before turning off an OpenXR add-on that stops VR (Disable and retry).
        For Each item In {"--launch", "--quiet", "--confirm-addons", "--game", context.GameRoot}
            start.ArgumentList.Add(item)
        Next
        monitor = New LaunchProgressMonitor(Me, context, start)
        sessionProcess = monitor.SessionProcess
        AddHandler monitor.Completed, Sub()
                                          Dim result = monitor.State
                                          ' A game that started without F12020VR's proxy says why (RendererLoad) instead.
                                          Dim renderer = If(result.Status?.RendererMessage, "")
                                          notice.Text = If(result.WindowReady, If(renderer <> "", renderer, "F1 2020 is running in a VR session. Its original files come back as soon as the game closes, even if you close this window."), result.Message)
                                          RefreshState()
                                      End Sub
        notice.Text = check.Note & "Starting the VR session…" & wheelNote
        sessionWatch.Start()
        RefreshState()
    End Sub

    ' Follows the session process to its end, then shows its final report.
    Private Sub WatchSession()
        If sessionProcess Is Nothing Then
            ' A session this window didn't start (F12020VR was opened again while it ran), followed through its lock.
            If VrSession.Running() Then RefreshSessionButtons() : Return
            sessionWatch.Stop()
            Dim ended = SessionStatus.Read(SessionStatus.PathFor(context))
            If ended IsNot Nothing AndAlso (ended.State = "Ready" OrElse ended.State = "Failed") Then notice.Text = ended.Message
            AfterSession(ended Is Nothing OrElse ended.State = "Failed")
            Return
        End If
        If Not sessionProcess.HasExited Then
            ' A Normal Launch session has no progress window: a game that started without F12020VR's proxy says why here.
            If monitor Is Nothing AndAlso Not rendererShown Then
                Dim current = SessionStatus.Read(SessionStatus.PathFor(context))
                If current IsNot Nothing AndAlso current.ProcessId = sessionProcess.Id AndAlso current.RendererMessage <> "" Then notice.Text = current.RendererMessage : rendererShown = True
            End If
            RefreshSessionButtons()
            Return
        End If
        rendererShown = False
        sessionWatch.Stop()
        Dim final = SessionStatus.Read(SessionStatus.PathFor(context))
        Dim failed = True
        If final IsNot Nothing AndAlso final.ProcessId = sessionProcess.Id AndAlso (final.State = "Ready" OrElse final.State = "Failed") Then
            notice.Text = final.Message : failed = final.State = "Failed"
        ElseIf monitor Is Nothing OrElse monitor.State Is Nothing OrElse monitor.State.WindowReady Then
            notice.Text = "The VR session stopped without a report. Open logs for details."
        End If
        sessionProcess.Dispose() : sessionProcess = Nothing
        AfterSession(failed)
    End Sub

    Private Sub AfterSession(failed As Boolean)
        ImportMenu()
        controlsTab.Reload()
        UpdateLastSession()
        RefreshState()
        FinishBackground(failed)
    End Sub

    ' automatic: when the window opens and an earlier session left files behind.
    Private Async Function RestoreAsync(automatic As Boolean) As Task
        If busy Then Return
        busy = True : RefreshState()
        Try
            notice.Text = "Restoring original files…"
            Dim theater = ""
            Await Task.Run(Sub()
                               context.RequireClosed()
                               VrSession.Exclusive(Sub() theater = VrSession.Restore(context))
                           End Sub)
            notice.Text = If(automatic, "F12020VR restored the files an interrupted VR session had left changed.", "Original files restored.") & If(theater = "", "", " " & theater)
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
        If BackgroundHost.KeepsRunningOnClose(SessionActive, e.CloseReason) Then
            ' F1 2020 runs with F12020VR's changes: the window goes to the notification area, where End session and Stop VR
            ' stay at hand, and F12020VR quits once the session has restored the files.
            e.Cancel = True
            SaveWindowPreferences()
            If Not sessionWatch.Enabled Then sessionWatch.Start()
            background.Enter(If(SessionRequests.VrState(RunningStatus()).GetValueOrDefault(True) = False, "VR stopped, F1 2020 runs on the monitor", "F1 2020 is running"),
                             "F12020VR restores the original game files when F1 2020 closes, then quits.")
            Return
        End If
        MyBase.OnFormClosing(e)
        If e.Cancel Then Return
        SaveWindowPreferences()
    End Sub

    ' The window's size, collapsed sections and Simple or Advanced view (never the settings themselves).
    Private Sub SaveWindowPreferences()
        If Not windowReady Then Return
        Dim normal = If(WindowState = FormWindowState.Normal, Size, RestoreBounds.Size)
        Dim preferences = WindowPreferences.Capture(normal, DeviceDpi, WindowState = FormWindowState.Maximized)
        preferences.CollapsedSections = collapsedSectionTitles
        preferences.SimpleView = SimpleViewShown
        preferences.Save(context)
    End Sub

    Private Sub ShowAbout(Optional topic As String = Nothing)
        Dim changed = False
        Using dialog As New AboutForm(context, availableUpdate, blocker:=AddressOf UpdateBlocker, initialTopic:=topic)
            AddHandler dialog.UpdatePreferenceChanged, Sub()
                                                           changed = True : availableUpdate = Nothing : updateNotice.Visible = False
                                                       End Sub
            dialog.ShowDialog(Me)
        End Using
        If changed AndAlso Not IsDisposed Then
            Dim recheck = StartupUpdateCheckAsync()
        End If
    End Sub

    ' Setup needs F1 2020 closed and the original files back.
    Private Function UpdateBlocker() As String
        If busy OrElse SessionActive Then Return "Close F1 2020 and wait until the launcher has restored the original files, then update."
        Return ""
    End Function

    Private Async Function StartupUpdateCheckAsync() As Task
        If Not UpdateService.IsInstalledPackage(context) Then Return
        Await CheckForUpdateAsync(AddressOf CheckReleaseAsync)
    End Function

    Private Async Function CheckReleaseAsync(token As Threading.CancellationToken) As Task(Of ReleaseUpdate)
        Using client = UpdateService.CreateClient()
            Return Await New UpdateService(client).CheckAsync(BuildInfo.Version, UpdatePreferences.Load(context).IncludeExperimentalReleases, token)
        End Using
    End Function

    ' Quiet: a failed check, or no public releases yet, shows nothing (public for the launcher tests).
    Public Async Function CheckForUpdateAsync(check As Func(Of Threading.CancellationToken, Task(Of ReleaseUpdate))) As Task
        Dim result As ReleaseUpdate
        Try
            result = Await check(lifetime.Token)
        Catch ex As Exception
            Return
        End Try
        If IsDisposed OrElse result Is Nothing Then Return
        If result.IsExperimental AndAlso Not UpdatePreferences.Load(context).IncludeExperimentalReleases Then Return
        availableUpdate = result
        updateNotice.Text = "Update available: " & result.Version.Text
        updateNotice.Visible = True
        tips.SetToolTip(updateNotice, result.Describe() & " is available. Click to download and install it.")
    End Function

    ' The update found at startup, if any (for the launcher tests).
    Public ReadOnly Property FoundUpdate As ReleaseUpdate
        Get
            Return availableUpdate
        End Get
    End Property

    Protected Overrides Sub OnFormClosed(e As FormClosedEventArgs)
        lifetime.Cancel() : tips.Dispose()
        sessionWatch.Stop() : exitTimer.Stop()
        background.Dispose() ' the notification-area icon goes with the window
        monitor?.Dispose()
        ' Only the handle: the session process keeps running and restores the files when the game closes.
        sessionProcess?.Dispose()
        wheelGuard?.Dispose()
        MyBase.OnFormClosed(e)
    End Sub

    ' The notification-area icon (for the launcher tests).
    Public ReadOnly Property NotificationArea As BackgroundHost
        Get
            Return background
        End Get
    End Property

    ' Brings the window to the front when F12020VR is started again, or back from the notification area.
    Public Sub ShowFromBackground()
        If IsDisposed Then Return
        exitTimer.Stop()
        If background.Active Then
            background.Leave()
            RefreshState()
            Return
        End If
        Show()
        If WindowState = FormWindowState.Minimized Then WindowState = FormWindowState.Normal
        Activate()
    End Sub
End Class
