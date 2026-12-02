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
    Private qualityBefore As Dictionary(Of String, String)
    Private ReadOnly sharedOncePerPair As New CheckBox With {.Name = "SharedOncePerPair", .Text = "Mirrors and reflections once per stereo pair (experimental)", .AutoSize = True}
    Private ReadOnly tabs As New ModernTabs With {.Name = "LauncherTabs", .Dock = DockStyle.Fill}
    Private ReadOnly hudFollow As New CheckBox With {.Name = "HudFollow", .Text = "Follow my view (off: stays where you recentered)", .AutoSize = True}
    Private hudDistance As ValueSlider
    Private hudSize As ValueSlider
    Private hudUp As ValueSlider
    Private hudRight As ValueSlider
    ' The Controls tab (ControlsTab.vb).
    Private controlsTab As ControlsTab
    Private seatUp As ValueSlider
    Private seatForward As ValueSlider
    Private seatRight As ValueSlider
    Private ReadOnly diagnostics As New CheckBox With {.Name = "DiagnosticLogging", .Text = "Enable diagnostic logging", .AutoSize = True}
    Private ReadOnly desktop As New Button With {.Name = "Launch", .Text = "Launch", .AutoSize = True}
    Private ReadOnly vr As New Button With {.Name = "LaunchVr", .Text = "Launch VR", .AutoSize = True}
    Private ReadOnly save As New Button With {.Name = "SaveSettings", .Text = "Save settings", .AutoSize = True}
    Private ReadOnly recover As New Button With {.Name = "RestoreOriginalFiles", .Text = "Restore original files", .AutoSize = True}
    Private ReadOnly logs As New Button With {.Name = "OpenLogs", .Text = "Open logs", .AutoSize = True}
    Private ReadOnly about As New Button With {.Name = "HelpAbout", .Text = "Help / About", .AutoSize = True, .Anchor = AnchorStyles.Right Or AnchorStyles.Top}
    ' Shown when the startup check found a newer release (DIRT3VR's header notice); opens Help / About to install it.
    Private ReadOnly updateNotice As New Button With {.Name = "UpdateAvailable", .AutoSize = True, .Visible = False, .Anchor = AnchorStyles.Right Or AnchorStyles.Top, .Margin = New Padding(0, 0, 8, 0)}
    Private ReadOnly tips As New ToolTip()
    Private ReadOnly lifetime As New Threading.CancellationTokenSource()
    Private availableUpdate As ReleaseUpdate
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
            ' The in-game menu's last save, if no session took it in yet.
            If settings.ImportMenuFiles(context) Then settings.Save(context)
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

        ' Tabs (General, Graphics with Resolution and Performance, HUD); each page scrolls on its own.
        Dim general = AddTabPage(tabs, "General")
        BuildGame(general) : BuildVr(general) : BuildDiagnostics(general)
        Dim graphicsTabs As New ModernTabs With {.Name = "GraphicsTabs", .Dock = DockStyle.Fill}
        Dim graphicsPage As New TabPage("Graphics") With {.Name = "GraphicsPage", .UseVisualStyleBackColor = False, .Padding = New Padding(6)}
        graphicsPage.Controls.Add(graphicsTabs) : tabs.TabPages.Add(graphicsPage)
        BuildResolution(AddTabPage(graphicsTabs, "Resolution"))
        BuildQuality(AddTabPage(graphicsTabs, "Quality"))
        BuildPerformance(AddTabPage(graphicsTabs, "Performance"))
        Dim seatAndHud = AddTabPage(tabs, "Seat & HUD")
        BuildSeat(seatAndHud)
        BuildHud(seatAndHud)
        BuildControls(AddTabPage(tabs, "Controls"))
        layout.Controls.Add(tabs, 0, 2)
        headers.AddRange(FindHeaders(tabs))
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
                                                If VrSession.DesktopNeedsSession(settings) Then
                                                    LaunchDesktopSession()
                                                Else
                                                    Using game = Session.LaunchDesktop(context, settings)
                                                        notice.Text = "F1 2020 is starting (process " & game.Id & "). No game files were changed."
                                                    End Using
                                                End If
                                            End Sub)
        AddHandler vr.Click, Sub() Run(AddressOf LaunchVr)
        AddHandler save.Click, Sub() Run(Sub()
                                             ReadSettings() : settings.Save(context)
                                             notice.Text = "Settings saved." & controlsTab.Commit()
                                         End Sub)
        AddHandler recover.Click, Async Sub() Await RestoreAsync(False)
        AddHandler logs.Click, Sub() Run(Sub() AboutForm.OpenFolder(Path.Combine(context.UserRoot, "logs")))
        AddHandler about.Click, Sub() ShowAbout()
        AddHandler updateNotice.Click, Sub() ShowAbout()
        AddHandler Shown, Async Sub() Await StartupUpdateCheckAsync()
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
        Dim header As New TableLayoutPanel With {.Dock = DockStyle.Fill, .AutoSize = True, .ColumnCount = 4, .RowCount = 1, .Margin = New Padding(0, 0, 0, 12)}
        header.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        header.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        header.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        header.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        header.Controls.Add(New PictureBox With {.Name = "Logo", .Image = LauncherArt.Logo(), .SizeMode = PictureBoxSizeMode.Zoom, .Size = New Size(84, 84), .Margin = New Padding(0, 0, 16, 0), .AccessibleName = "F12020VR logo"}, 0, 0)
        Dim names As New FlowLayoutPanel With {.AutoSize = True, .FlowDirection = FlowDirection.TopDown, .WrapContents = False, .Anchor = AnchorStyles.Left, .Margin = New Padding(0)}
        names.Controls.Add(New Label With {.Text = "F12020VR", .Font = New Font("Segoe UI", 20, FontStyle.Bold), .AutoSize = True, .Margin = New Padding(0)})
        names.Controls.Add(New Label With {.Name = "Subtitle", .Text = "VR for F1 2020 · version " & BuildInfo.Version & If(BuildInfo.Channel = "Experimental", " (Experimental)", ""), .AutoSize = True, .Margin = New Padding(2, 2, 0, 0)})
        header.Controls.Add(names, 1, 0)
        header.Controls.Add(updateNotice, 2, 0)
        header.Controls.Add(about, 3, 0)
        Return header
    End Function

    Private Sub BuildGame(body As Control)
        Dim section = LauncherLayout.Section(body, "Game")
        LauncherLayout.Field(section, "Game folder", New Label With {.Text = context.GameRoot, .AutoSize = True, .Name = "GameFolder"})
        LauncherLayout.Field(section, "Executable", New Label With {.Text = InstallContext.Dx12ExecutableName & " (DirectX 12), for play and VR.", .AutoSize = True})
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
        stereo.Checked = settings.VrStereo
        LauncherLayout.Field(section, "3D", stereo)
        ' Per-part 3D: the cockpit is always 3D with the box above; the other parts can stay on the flat screen.
        vr3dCarViews.Checked = settings.Vr3dCarViews : vr3dCinematic.Checked = settings.Vr3dCinematic
        Dim parts As New FlowLayoutPanel With {.AutoSize = True, .FlowDirection = FlowDirection.TopDown, .WrapContents = False, .Margin = New Padding(0)}
        parts.Controls.Add(vr3dCarViews) : parts.Controls.Add(vr3dCinematic)
        LauncherLayout.Field(section, "3D views", parts)
        section.Controls.Add(New Label With {.Name = "Vr3dNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "The cockpit and T-cam are 3D whenever 3D is on. Intro videos, menus and loading screens stay on the flat screen in front of you, and so do the nose and chase cameras or replays' TV cameras when their box is off. The Toggle VR key (Controls) switches between 3D and the flat screen at any time."})
        vr3dCarViews.Enabled = stereo.Checked : vr3dCinematic.Enabled = stereo.Checked
        AddHandler stereo.CheckedChanged, Sub()
                                              vr3dCarViews.Enabled = stereo.Checked : vr3dCinematic.Enabled = stereo.Checked
                                          End Sub
        steadyCamera.Checked = settings.VrSteadyCamera
        LauncherLayout.Field(section, "Camera", steadyCamera)
        section.Controls.Add(New Label With {.Name = "SteadyCameraNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "F1 2020 moves its onboard cameras by itself with G-forces, cornering, speed, kerbs, bumps and hits. In the headset your own head moves the view, so VR sessions turn this off for the whole session. Normal Launch keeps the game's own camera."})
        skipVideos.Checked = settings.SkipIntroVideos
        LauncherLayout.Field(section, "Videos", skipVideos)
    End Sub

    ' A tab page with its own scrolling stack of sections.
    Private Shared Function AddTabPage(owner As TabControl, title As String) As VerticalStack
        ' A tab's text shows "&" as written (the native tab control would take it for a shortcut key).
        Dim page As New TabPage(title.Replace("&", "&&")) With {.Name = title.Replace(" ", "") & "Page", .UseVisualStyleBackColor = False, .Padding = New Padding(12), .AutoScroll = True}
        Dim body = LauncherLayout.Stack()
        page.Controls.Add(body) : owner.TabPages.Add(page)
        Return body
    End Function

    ' Graphics > Resolution: the 3D render size and the flat screen's window.
    Private Sub BuildResolution(body As Control)
        Dim section = LauncherLayout.Section(body, "Resolution")
        For Each item In LauncherSettings.VrRenderScales
            scaleChoice.Items.Add(item & "%")
        Next
        Dim scaleIndex = Array.IndexOf(LauncherSettings.VrRenderScales, settings.VrRenderScale)
        scaleChoice.SelectedIndex = If(scaleIndex >= 0, scaleIndex, Array.IndexOf(LauncherSettings.VrRenderScales, 100))
        LauncherLayout.StyleChoice(scaleChoice, Me)
        LauncherLayout.Field(section, "3D render scale", scaleChoice)
        section.Controls.Add(New Label With {.Name = "VrRenderScaleNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "In 3D, F1 2020 renders at the headset's per-eye resolution times this scale (Check runtime and headset shows it). Lower it for a higher frame rate."})
        fieldOfView = New ValueSlider("VrFieldOfView", LauncherSettings.MinimumFieldOfView(settings.VrHelmetView), 100,
                                      Math.Clamp(settings.VrFieldOfView, LauncherSettings.MinimumFieldOfView(settings.VrHelmetView), 100), " %")
        LauncherLayout.Field(section, "3D field of view", fieldOfView)
        helmetView.Checked = settings.VrHelmetView
        helmetView.Enabled = settings.VrHelmetView OrElse fieldOfView.Value < 100
        section.Controls.Add(helmetView)
        section.Controls.Add(New Label With {.Name = "VrFieldOfViewNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "Below 100 % the edges of each eye's view are cut off and F1 2020 renders that many fewer pixels, without stretching the picture, for a higher frame rate. Helmet view cuts only the top and bottom, like looking out of a helmet, and goes down to 50 %; without it the field of view stops at 70 %."})
        AddHandler fieldOfView.ValueChanged, Sub() helmetView.Enabled = helmetView.Checked OrElse fieldOfView.Value < 100
        ' Helmet view goes down to 50 %; unticking it moves a lower value back up to 70 %.
        AddHandler helmetView.CheckedChanged, Sub()
                                                  fieldOfView.Minimum = LauncherSettings.MinimumFieldOfView(helmetView.Checked)
                                                  helmetView.Enabled = helmetView.Checked OrElse fieldOfView.Value < 100
                                              End Sub
        For Each item In LauncherSettings.VrWindowSizes
            windowChoice.Items.Add(item.Width & " × " & item.Height)
        Next
        windowChoice.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.VrWindowSizes, (settings.VrWindowWidth, settings.VrWindowHeight)))
        LauncherLayout.StyleChoice(windowChoice, Me)
        LauncherLayout.Field(section, "Game window", windowChoice)
        section.Controls.Add(New Label With {.Name = "VrWindowNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "On the flat virtual screen F1 2020 runs in a window of this size. Your display settings come back when the game closes."})
    End Sub

    ' Graphics > Performance: optional, each trades looks for frame rate in 3D (docs/research/performance.md).
    Private Sub BuildPerformance(body As Control)
        Dim section = LauncherLayout.Section(body, "Performance")
        lighterReflections.Checked = settings.LighterReflections
        LauncherLayout.Field(section, "Reflections", lighterReflections)
        section.Controls.Add(New Label With {.Name = "LighterReflectionsNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "The car's reflections update one side per frame at half resolution, the mirrors take turns and drop crowd, particles and extra detail. Mirrors and reflections are the most expensive part of each frame in 3D."})
        sharedOncePerPair.Checked = settings.SharedOncePerPair
        LauncherLayout.Field(section, "Shared work", sharedOncePerPair)
        section.Controls.Add(New Label With {.Name = "SharedOncePerPairNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "Each stereo pair is two game frames. With this on, the mirrors and car reflections are drawn on one of them and the other eye reuses them (5 ms old). Shadows are always drawn for each eye."})
        BuildRecommendation(body)
    End Sub

    ' Graphics > Quality (DIRT3VR's VR quality): a VR preset or each of F1 2020's own options, for VR sessions only. The
    ' graphics file is journaled and put back after the session; options left on Game setting keep the game's own.
    Private Sub BuildQuality(body As Control)
        Dim section = LauncherLayout.Section(body, "VR quality")
        section.Controls.Add(New Label With {.Name = "VrQualityNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "F1 2020's own graphics options, for VR sessions only: Game setting keeps what you set in the game, shown beside it. The VR presets are F12020VR's, from VR Ultra to VR Potato; in 3D each headset frame is two game frames, so mirrors, car reflections and crowd cost twice. Your settings come back when the game closes."})
        vrQuality = New QualityChoices(section, Me, "VrQuality")
        vrQuality.Values = settings.VrGraphicsQuality
        vrQuality.ShowGame(GraphicsCatalog.Current.ReadGame(context))
        section.Controls.Add(qualityUndo)
        AddHandler vrQuality.PresetApplying, Sub()
                                                 qualityBefore = vrQuality.Values : qualityUndo.Enabled = True
                                             End Sub
        AddHandler qualityUndo.Click, Sub()
                                          If qualityBefore Is Nothing Then Return
                                          vrQuality.Values = qualityBefore : qualityBefore = Nothing : qualityUndo.Enabled = False
                                          notice.Text = "The VR quality options are back to how they were before the preset."
                                      End Sub
    End Sub

    ' Graphics > Performance > Recommendation (DIRT3VR's Recommend for this PC): from the last 3D session's measurement.
    Private Sub BuildRecommendation(body As Control)
        Dim section = LauncherLayout.Section(body, "Recommendation")
        section.Controls.Add(lastSession)
        Dim buttons As New FlowLayoutPanel With {.AutoSize = True, .WrapContents = False, .Margin = New Padding(0)}
        buttons.Controls.Add(recommendButton) : buttons.Controls.Add(undoRecommend)
        LauncherLayout.Field(section, "3D frame rate", buttons)
        section.Controls.Add(New Label With {.Name = "RecommendNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "Reads the last 3D session's measured frame rate. If that session ran the same 3D field of view, VR quality and Performance settings, then when the GPU held the frame rate back it turns on Lighter mirrors and car reflections, brings heavier options down to VR Balanced, or lowers the 3D render scale (below 80%, VR Performance first); when the GPU had plenty to spare it raises the scale a step; when the CPU was the limit it lowers crowd, mirrors, particles and ground cover a step (a lower scale wouldn't help). One kind of change at a time. It changes only the controls: Undo brings them back, and nothing is kept until Save settings or Launch VR."})
        AddHandler recommendButton.Click, Sub() RecommendGraphics()
        AddHandler undoRecommend.Click, Sub() UndoRecommendation()
        UpdateLastSession()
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

    ' The HUD panel in 3D (src/hud_placement.h): distance in 5 cm steps, size in 5 % steps, offsets in cm.
    Private Sub BuildHud(body As Control)
        Dim section = LauncherLayout.Section(body, "HUD")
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
        section.Controls.Add(New Label With {.Name = "HudNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "In 3D the game's HUD is shown on its own panel. Size 100 % makes the panel as wide as it is far away, so it keeps its size at any distance."})
    End Sub

    ' The seat in 3D (src/vr_menu.h): 5 mm steps, within 50 cm; the in-game menu (Tab in 3D) moves it live.
    Private Sub BuildSeat(body As Control)
        Dim section = LauncherLayout.Section(body, "Seat")
        Dim limit = LauncherSettings.SeatLimitMm \ 5
        seatUp = New ValueSlider("SeatUp", -limit, limit, Math.Clamp(settings.SeatUpMm \ 5, -limit, limit), " cm", 2D)
        LauncherLayout.Field(section, "Height", seatUp)
        seatForward = New ValueSlider("SeatForward", -limit, limit, Math.Clamp(settings.SeatForwardMm \ 5, -limit, limit), " cm", 2D)
        LauncherLayout.Field(section, "Forward", seatForward)
        seatRight = New ValueSlider("SeatRight", -limit, limit, Math.Clamp(settings.SeatRightMm \ 5, -limit, limit), " cm", 2D)
        LauncherLayout.Field(section, "Sideways", seatRight)
        section.Controls.Add(New Label With {.Name = "SeatNote", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8),
            .Text = "Moves your head in the car from where the headset was recentered. In 3D, Tab or the left-stick click opens the seat and HUD menu: arrows or the D-pad move the seat (with Shift or X held: sideways), H or Y goes to the next page, Enter or A saves. Wheel buttons can be bound on the menu's Wheel page."})
    End Sub

    ' Controls: recentering, the Toggle VR key, the seat menu's wheel buttons and the controllers (ControlsTab.vb).
    Private Sub BuildControls(body As Control)
        controlsTab = New ControlsTab(Me, context, settings, Sub(text) notice.Text = text, tips)
        controlsTab.Build(body)
    End Sub

    ' A key for the Controls tab's recenter or Toggle VR key button while it waits for one.
    Protected Overrides Function ProcessCmdKey(ByRef msg As Message, keyData As Keys) As Boolean
        If controlsTab IsNot Nothing AndAlso controlsTab.CaptureKey(keyData) Then Return True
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
            hudFollow.Checked = settings.HudFollow
            hudDistance.Value = Math.Clamp(settings.HudDistanceCm \ 5, 3, 400) : hudSize.Value = Math.Clamp(settings.HudSize \ 5, 2, 40)
            hudUp.Value = Math.Clamp(settings.HudUp, -100, 60) : hudRight.Value = Math.Clamp(settings.HudRight, -100, 100)
            Dim limit = LauncherSettings.SeatLimitMm \ 5
            seatUp.Value = Math.Clamp(settings.SeatUpMm \ 5, -limit, limit) : seatForward.Value = Math.Clamp(settings.SeatForwardMm \ 5, -limit, limit)
            seatRight.Value = Math.Clamp(settings.SeatRightMm \ 5, -limit, limit)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            notice.Text = ex.Message
        End Try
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
        settings.VrStereo = stereo.Checked
        settings.Vr3dCarViews = vr3dCarViews.Checked : settings.Vr3dCinematic = vr3dCinematic.Checked
        settings.VrSteadyCamera = steadyCamera.Checked
        settings.SkipIntroVideos = skipVideos.Checked
        settings.LighterReflections = lighterReflections.Checked
        settings.SharedOncePerPair = sharedOncePerPair.Checked
        settings.HudFollow = hudFollow.Checked
        settings.HudDistanceCm = hudDistance.Value * 5 : settings.HudSize = hudSize.Value * 5
        settings.HudUp = hudUp.Value : settings.HudRight = hudRight.Value
        settings.SeatUpMm = seatUp.Value * 5 : settings.SeatForwardMm = seatForward.Value * 5 : settings.SeatRightMm = seatRight.Value * 5
        If scaleChoice.SelectedIndex >= 0 Then settings.VrRenderScale = LauncherSettings.VrRenderScales(scaleChoice.SelectedIndex)
        settings.VrHelmetView = helmetView.Checked : settings.VrFieldOfView = fieldOfView.Value
        settings.VrGraphicsQuality = vrQuality.Values
        settings.DiagnosticLogging = diagnostics.Checked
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
                               "Supported F1 2020 found (Steam build 6711724). Launch VR shows the race in head-tracked 3D; menus and loading screens appear on a flat screen in front of you."))
        Catch ex As IOException
            state.Text = ex.Message
        End Try
        Dim idle = Not busy AndAlso Not SessionActive
        desktop.Enabled = valid AndAlso idle AndAlso Not files.Pending
        vr.Enabled = valid AndAlso idle
        recover.Enabled = idle AndAlso files.Pending
    End Sub

    ' Normal Launch with game changes (ProJict 8f2c8569): the same session process as Launch VR, in desktop mode, so the
    ' game's files come back when it closes, even if this window was closed meanwhile.
    Private Sub LaunchDesktopSession()
        settings.Save(context)
        context.ValidateGame() : context.RequireClosed()
        If SessionActive Then Throw New IOException("A session is already running.")
        Dim start As New ProcessStartInfo(Environment.ProcessPath) With {.UseShellExecute = False, .CreateNoWindow = True}
        For Each item In {"--launch", "--quiet", "--desktop", "--game", context.GameRoot}
            start.ArgumentList.Add(item)
        Next
        sessionProcess = Process.Start(start)
        If sessionProcess Is Nothing Then Throw New IOException("F1 2020 could not start.")
        monitor = Nothing
        notice.Text = "F1 2020 is starting with F12020VR's game changes (skipped intro videos). Its original files come back when the game closes."
        sessionWatch.Start()
        RefreshState()
    End Sub

    Private Sub LaunchVr()
        ReadSettings() : settings.Save(context)
        context.ValidateGame() : context.RequireClosed()
        If SessionActive Then Throw New IOException("A VR session is already running.")
        Dim wheelNote = controlsTab.Commit()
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
        notice.Text = "Starting the VR session…" & wheelNote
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
        ImportMenu()
        controlsTab.Reload()
        UpdateLastSession()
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

    Private Sub ShowAbout()
        Dim changed = False
        Using dialog As New AboutForm(context, availableUpdate, blocker:=AddressOf UpdateBlocker)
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
