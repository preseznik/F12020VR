Imports System.Drawing
Imports System.Net.Http
Imports System.Threading
Imports System.Windows.Forms

' Help / About, after DiRT2VR launcher/AboutForm.vb (05d3cf9): the logo, version, channel and build, update checks
' against GitHub Releases (DIRT3VR launcher/AboutForm.vb 0bb2fdf) and the instructions.
Public Class AboutForm
    Inherits LauncherForm

    Public Event UpdatePreferenceChanged()
    Private ReadOnly context As InstallContext
    Private ReadOnly helpTabs As New ModernTabs With {.Dock = DockStyle.Fill, .Name = "HelpTabs"}
    Private ReadOnly instructions As InstructionsView
    Private ReadOnly aboutTab As TabPage, aboutContent As Control
    Private ReadOnly client As HttpClient
    Private ReadOnly ownsClient As Boolean
    Private ReadOnly sessionBlocker As Func(Of String)
    Private ReadOnly startInstaller As Action(Of ProcessStartInfo)
    Private ReadOnly confirmRollback As Func(Of ReleaseUpdate, Boolean)
    Private ReadOnly cancellation As New CancellationTokenSource()
    Private ReadOnly checkButton As New Button With {.Name = "CheckUpdates", .Text = "Check for updates", .AutoSize = True}
    Private ReadOnly installButton As New Button With {.Name = "InstallUpdate", .Text = "Download and install", .AutoSize = True, .Enabled = False}
    Private ReadOnly notesButton As New Button With {.Name = "UpdateReleaseNotes", .Text = "Release notes", .AutoSize = True, .Enabled = False}
    Private ReadOnly rollbackButton As New Button With {.Name = "ReturnToStable", .Text = "Return to stable…", .AutoSize = True, .Visible = BuildInfo.Experimental}
    Private ReadOnly experimental As New CheckBox With {.Name = "ExperimentalUpdates", .Text = "Include experimental releases", .AutoSize = True}
    Private ReadOnly status As New Label With {.Name = "UpdateStatus", .AutoSize = True, .UseMnemonic = False, .MaximumSize = New Size(480, 0), .Text = "Check GitHub Releases for a newer version. No GitHub account is needed."}
    Private ReadOnly downloadBar As New ProgressBar With {.Name = "UpdateProgress", .Visible = False, .Width = 200, .Height = 16}
    Private availableUpdate As ReleaseUpdate
    Private working As Boolean
    Private checkGeneration As Integer
    Private restoringPreference As Boolean

    ' The instructions, one topic per subject (DIRT3VR's layout); each tab's Instructions link opens its own topic.
    Public Const HelpStart As String = "Getting started", HelpVr As String = "Playing in VR", HelpDirect As String = "Practice and Race",
                 HelpAssists As String = "Difficulty and assists", HelpGraphics As String = "VR graphics and performance", HelpDesktop As String = "Graphics on the monitor",
                 HelpHud As String = "HUD and seat", HelpControls As String = "Recentering and Toggle VR",
                 HelpDriving As String = "Driving controls", HelpRuntime As String = "VR runtime and add-ons",
                 HelpProfiles As String = "Settings profiles and defaults", HelpUpdates As String = "Updates", HelpFiles As String = "Restoring files",
                 HelpLogs As String = "Logs and problems"

    Private Shared Function Paragraphs(ParamArray parts As String()) As String
        Return String.Join(Environment.NewLine & Environment.NewLine, parts)
    End Function

    Public Shared ReadOnly Topics As IReadOnlyList(Of HelpTopic) = {
        New HelpTopic(HelpStart, Paragraphs(
            "F12020VR plays the Steam version of F1 2020 in VR: races in head-tracked 3D, menus on a flat screen in front of you. It runs the game's DirectX 12 version and changes game files only while a session runs. Keep the launcher in the F12020VR folder that Setup made inside the F1 2020 folder.",
            "Start your headset's software first (Virtual Desktop for VDXR, or SteamVR with the headset connected), then choose Launch VR. F12020VR checks the runtime and the headset, puts its files in place for this session, starts F1 2020 in a window and puts the original files back when the game closes. Launch starts F1 2020 on the monitor, with the choices under Graphics > Desktop and Launcher > Session.",
            "While a session runs, Launch VR becomes End session, which closes F1 2020 as its own window's close button would. Stop VR beside it turns the headset off and keeps F1 2020 running on the monitor, still with the VR graphics settings, until it closes. You can close the launcher meanwhile: F12020VR stays in the notification area, where its icon offers the same two, and quits once the original files are back.",
            "Save settings keeps the current choices for next time, as Launch and Launch VR do. The Instructions link on each tab opens its topic here, and F1 opens this window.")),
        MainForm.ViewsTopic(),
        New HelpTopic(HelpVr, Paragraphs(
            "In 3D F1 2020 renders one eye per frame at your headset's per-eye resolution times the 3D render scale, so each headset frame is two game frames. The cockpit and T-cam are always 3D; the nose and chase cameras and replays' TV cameras are 3D when their boxes under Launcher > Session > 3D views are on. Intro videos, menus, loading screens and the pause menu stay on the flat screen in front of you.",
            "Sit as you drive and press the recenter key (F11 unless you change it under Controls > VR) to centre the view. The Toggle VR key (F12) switches between 3D and the flat screen at any time. F1 2020's own camera movement with G-forces, kerbs and bumps is off in VR (Graphics > VR rendering > Camera), as your head moves the view.",
            "The game keeps running, reading your wheel and controllers and sending force feedback, when its window isn't in focus, so clicking another window doesn't pause the race. The HUD has its own panel (see " & HelpHud & ").",
            "Known limits: F1 2020's TAA, checkerboard rendering and FidelityFX need the previous frame, which in 3D is the other eye's, so 3D sessions use CMAA2, DLSS (both eyes then render one wider view) or no anti-aliasing. A high render scale costs frame rate.")),
        New HelpTopic(HelpDirect, Paragraphs(
            "Launcher > Session > Launch mode chooses what Launch and Launch VR start. Normal opens F1 2020's menus for careers, Grand Prix, Time Trial and multiplayer. Practice puts you on the track alone; Race puts you on the grid with the chosen number of opponents, from the chosen grid position. Choose the track, weather, car (driver and team), laps, camera, and whether F1 2020 quits after the finish or starts the same session again.",
            "Both go through F1 2020's own benchmark start with the car left to you: it has its default setup, Controls > Driving's bindings apply (F1 2020's own for actions you didn't bind), and the other cars are the game's AI. The camera you chose is set before the start lights. The results and screenshots that the benchmark start saves are removed afterwards; careers and saves are untouched.",
            "AI difficulty and assists for these starts are under Launcher > Difficulty and assists (see " & HelpAssists & ").")),
        New HelpTopic(HelpAssists, Paragraphs(
            "Launcher > Difficulty and assists sets F1 2020's AI difficulty (0 easiest to 110 hardest), gearbox (automatic, manual with suggested gear, or manual), braking assist, ABS, traction control, racing line, damage and flashbacks for Practice and Race. Game setting keeps what you chose in F1 2020 under Settings > Gameplay and Assists.",
            "The choices apply to the launched session only: F12020VR answers the game's own reads of these settings while it runs and never writes them into your F1 2020 profile, so careers and Grand Prix keep your settings. As in F1 2020, ABS can only be off with braking assist off, so choosing one adjusts the other. Normal launches use the game's settings; change those in its menus.")),
        New HelpTopic(HelpGraphics, Paragraphs(
            "Graphics > Graphics preset picks F12020VR's VR presets, from VR Ultra to VR Potato. Recommend for this PC tunes them from your last 3D session's measured frame rate, and can be undone. Quality settings lists each of F1 2020's own options for VR sessions; Game setting keeps the game's.",
            "VR rendering: the 3D render scale multiplies the headset's per-eye resolution (Settings > Headset check shows the result). A 3D field of view below 100 % trims the edges of each eye's view so the game renders fewer pixels; Helmet view trims only the top and bottom. Anti-aliasing in 3D is CMAA2, F1 2020's edge smoothing within one frame, DLSS (NVIDIA RTX cards; DLSS mode sets how small the game renders before DLSS enlarges it: Quality 67 %, Balanced 58 %, Performance 50 %, Ultra Performance 33 % per side; DLSS sharpening adds DLSS's own sharpening), or off. Settings > Launcher preferences > Tutorial shows the full explanation under every option. Reflections lightens the mirrors and car reflections, and Shared work draws them once per stereo pair.",
            "VR screen sets the size of the flat screen's game window, and how far away and how large the flat screen appears in the headset (1.5-6 m; at 100 % it is as wide as it is far away). All of these are for VR sessions only; your F1 2020 settings come back when the game closes.",
            "To see how a setting runs, turn on Settings > Diagnostics > FPS, GPU + CPU usage: in 3D a small strip below your view or below the HUD shows the frame rate against the headset's refresh rate (amber when it falls below 95 %), the graphics card's load and the processor's.")),
        New HelpTopic(HelpDesktop, Paragraphs(
            "Graphics > Desktop and Desktop quality are for Launch on the monitor: display mode, resolution, VSync, anti-aliasing and F1 2020's own quality options. F1 2020 starts with them instead of its own graphics settings, which come back when the game closes. Game setting keeps what you set in the game.",
            "When nothing needs changing (every choice on Game setting, Normal launch mode, intro videos kept and no driving controls for Normal launches), Launch starts the unmodified game.")),
        New HelpTopic(HelpHud, Paragraphs(
            "In 3D the game's HUD is on its own panel. Graphics > VR HUD places it: Placement, Distance, Size (at 100 % it is as wide as it is far away, so it keeps its size at any distance), Height and Sideways. Controls > Seat moves your head in the car (Height, Forward, Sideways) from where you recentered.",
            "In 3D, Tab or the left-stick click opens the seat and HUD menu in the headset: the arrows or the D-pad move the seat (with Shift or X held: sideways), H or Y goes to the next page and Enter or A saves. A wheel or button box can work it too: bind its buttons under Controls > Seat > Seat and HUD menu, or on the menu's Wheel page in the headset. What you save in the headset shows in the launcher after the session.")),
        New HelpTopic(HelpControls, Paragraphs(
            "Controls > VR: the recenter key (F11 by default) turns the view to face forward from where you sit and keeps the horizon level, unless you turn that off for a headset that sits tilted. A controller, wheel or button-box button can recenter too: F12020VR reads it without taking it over, and F1 2020 still receives the button, so pick one the game doesn't use.",
            "The Toggle VR key (F12 by default, or None) switches a 3D session to the flat screen with F1 2020's own view, and back: for a view that looks wrong or uncomfortable. A controller, wheel or button-box button can toggle too, as with recentering; it must be a different button from the recenter one.")),
        New HelpTopic(HelpDriving, Paragraphs(
            "Controls > Driving binds keys, controller, wheel, pedal and shifter inputs, calibrates them and sets each wheel's force feedback, instead of F1 2020's menus. Live input shows your devices as Windows sees them, whether F1 2020 has a preset of its own for each, and tests rumble and force feedback.",
            "Sessions write your bindings into F1 2020's own preset for each device and put the preset back afterwards; actions you don't bind keep F1 2020's. A device F1 2020 has no preset for gets one for the session with only the actions you bind. Practice and Race always use them, Normal launches when you choose.",
            "Launch VR and Launch check the controllers your bindings and buttons use. A wheel Windows gave a new identity (another USB port, a driver update) is followed, its bindings and buttons with it; a bound device that isn't connected is named, with Launch anyway or Cancel launch. Don't ask again turns that question off; Controls > Controllers turns it back on.",
            "Cockpit steering wheel: F1 2020 turns the wheel in the cockpit 180° each way at full steering, whatever your wheel's rotation. Follow turns the wheel and the driver's hands with yours, degree for degree, up to 180°: set Your wheel's rotation to the lock-to-lock rotation in your wheel's driver software.",
            "Controller rumble makes F1 2020's own Xbox controller rumble stronger (300% by default; 100% is the game's own) and adds Engine and Braking rumble the game doesn't have, made from its UDP telemetry: Engine hums with the revs and pulses at the rev limiter, Braking rumbles as you brake at speed, with a fast pulse when a wheel locks. Only a controller you drive with gets them. Sessions turn F1 2020's UDP telemetry on for themselves and keep it on this PC; your own telemetry (SimHub, a dashboard, a motion rig) is read when it is on with format 2020 and still sent on. Because of rumble, Launch also runs as a session (the files it changes are restored after); set Strength to 100% and Engine and Braking to Off to start F1 2020 untouched.")),
        New HelpTopic(HelpRuntime, Paragraphs(
            "Settings > Paths and runtime shows the F1 2020 folder in use; Choose game folder… switches to another one, which keeps its own launcher settings. It also chooses the OpenXR runtime: the system default (the one your headset software made active), VDXR (Virtual Desktop), SteamVR or Other. F12020VR needs a 64-bit runtime. For Other, or when VDXR or SteamVR isn't found, use Browse… to choose the runtime's .json file. Settings > Headset check starts the runtime briefly, without the game, and shows the headset and the per-eye resolution 3D renders at. With SteamVR, its automatic desktop theater stays off while F1 2020 runs, and your own setting comes back afterwards.",
            "Some OpenXR add-ons (API layers such as overlays, toolkits or ReShade) can stop VR from starting. Launch VR and the headset check then name the add-on and offer Disable and retry: it is turned off for F1 2020 only, other apps keep using it and nothing is uninstalled. Remember keeps that choice; Settings > VR compatibility > OpenXR add-ons… turns remembered add-ons back on, and F12020VR asks again when an add-on's registration changes.")),
        New HelpTopic(HelpProfiles, Paragraphs(
            "Settings > Settings profiles keeps named presets of your 3D, graphics and quality, direct start, difficulty and assists, VR screen, recenter and Toggle VR key, startup, appearance and logging choices for this installation. Save as new profile and Overwrite profile store the current controls in a profile without saving the launcher's settings; Load copies a profile into the controls and asks before replacing unsaved changes. Import adds a profile file without loading it, and Export writes the selected one. Your seat, HUD placement, controller buttons, game saves and local paths are never in a profile.",
            "Settings > Launcher preferences > Restore launcher defaults puts every launcher choice back to its default; the VR runtime locations and your seat position are kept. Like loading a profile, it changes only the controls: nothing is saved until Save settings or Launch VR.")),
        New HelpTopic(HelpUpdates, Paragraphs(
            "F12020VR checks GitHub Releases when it opens and shows Update available when there is a newer version; Help / About downloads it, checks it against GitHub's checksum and runs Setup.",
            "F12020VR starts in the Experimental ring: Experimental builds receive Experimental releases (Include experimental releases). Stable builds receive only Stable ones. Return to stable installs the newest Stable release after backing up your launcher preferences.")),
        New HelpTopic(HelpFiles, Paragraphs(
            "A session changes only the game files it needs, each recorded before it changes: F12020VR's renderer (dxgi.dll) in the F1 2020 folder; hardware_settings_config.xml in Documents\My Games\F1 2020\hardwaresettings (the window, and the VR or monitor graphics choices); F1 2020's controller presets in its actionmaps folder, when Controls > Driving applies (with one added, then removed, for a wheel, pedal set or shifter it has no preset for); and for Practice and Race the benchmark file in its benchmark folder.",
            "When the game closes they are put back, and the results and screenshots a Practice or Race start saved are removed. If the PC or the launcher stopped during a session, the launcher restores the files the next time it opens, or choose Restore original files. Settings you change in the game during a session are kept. F12020VR never writes your F1 2020 profile, careers or saves.")),
        New HelpTopic(HelpLogs, Paragraphs(
            "Open logs shows one folder per session: session.txt (runtime, headset, window size, the direct start and assists) and, with Settings > Diagnostics > Logging on, the renderer's detailed log. Include the session's folder when you report a problem. Settings > Diagnostics > Clean up lists older logs, installed update downloads and a crashed session's leftovers in the game folder, and moves the ones you tick to the Recycle Bin.",
            "If VR doesn't start, Settings > Headset check tests the runtime and headset without the game. If the game closed unexpectedly, the launcher says so and restores the files; Graphics > Graphics preset shows how the last 3D session performed.",
            "If F1 2020 starts without F12020VR (flat, no headset view, none of the session's changes), the launcher says why once the game window opens: antivirus removed F12020VR's dxgi.dll from the game folder, another mod or tool replaced it (ReShade, for one), or Windows' 'prefer system32 images' rule applies, which F12020VR also checks before it changes any file. The session's renderer-load.json records what was found."))}

    Public Sub New(value As InstallContext, Optional knownUpdate As ReleaseUpdate = Nothing, Optional updateClient As HttpClient = Nothing,
                   Optional blocker As Func(Of String) = Nothing, Optional installerStarter As Action(Of ProcessStartInfo) = Nothing,
                   Optional rollbackConfirmation As Func(Of ReleaseUpdate, Boolean) = Nothing, Optional initialTopic As String = Nothing)
        context = value
        ownsClient = updateClient Is Nothing
        client = If(updateClient, UpdateService.CreateClient())
        sessionBlocker = If(blocker, New Func(Of String)(Function() ""))
        startInstaller = If(installerStarter, New Action(Of ProcessStartInfo)(Sub(start) Process.Start(start)?.Dispose()))
        confirmRollback = If(rollbackConfirmation, New Func(Of ReleaseUpdate, Boolean)(
            Function(target) MessageBox.Show(Me, "Installed: " & BuildInfo.Version & " (Experimental)" & vbCrLf & "Stable: " & target.Version.Text & vbCrLf & vbCrLf &
                "Install the stable release? Your launcher preferences are backed up first and experimental updates are turned off.",
                "Return to stable", MessageBoxButtons.OKCancel, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) = DialogResult.OK))
        instructions = New InstructionsView(Topics, If(initialTopic, HelpStart))
        Text = "F12020VR — Help / About"
        Icon = LauncherArt.AppIcon()
        Font = New Font("Segoe UI", 10)
        AutoScaleMode = AutoScaleMode.Dpi
        ClientSize = New Size(760, 620) : MinimumSize = New Size(520, 480)
        StartPosition = FormStartPosition.CenterParent
        ShowInTaskbar = False : MinimizeBox = False : MaximizeBox = True
        Dim aboutPage As New TabPage("About") With {.UseVisualStyleBackColor = False, .BackColor = BackColor, .AutoScroll = True}
        aboutTab = aboutPage
        Dim instructionsPage As New TabPage("Instructions") With {.UseVisualStyleBackColor = False, .BackColor = BackColor, .Padding = New Padding(16)}
        helpTabs.TabPages.AddRange({aboutPage, instructionsPage})
        If initialTopic IsNot Nothing Then helpTabs.SelectedIndex = 1 ' A tab's Instructions link.
        instructions.Dock = DockStyle.Fill
        instructionsPage.Controls.Add(instructions)
        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Top, .AutoSize = True, .Padding = New Padding(20), .ColumnCount = 2}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        aboutPage.Controls.Add(layout)
        aboutContent = layout
        Dim logo As New PictureBox With {.Name = "AboutLogo", .Image = LauncherArt.Logo(), .SizeMode = PictureBoxSizeMode.Zoom, .Size = New Size(160, 160), .Margin = New Padding(0, 0, 20, 12)}
        layout.Controls.Add(logo, 0, 0)
        layout.SetRowSpan(logo, 4)
        Dim column As New FlowLayoutPanel With {.AutoSize = True, .FlowDirection = FlowDirection.TopDown, .WrapContents = False, .Dock = DockStyle.Fill}
        layout.Controls.Add(column, 1, 0)
        AddText(column, "F12020VR", 20, True)
        Dim revision = BuildInfo.FullVersion.Split("+"c).Skip(1).FirstOrDefault()
        AddText(column, "Version " & BuildInfo.Version & " — " & BuildInfo.Channel & Environment.NewLine & "Build: " & If(revision Is Nothing, "local", revision.Substring(0, Math.Min(12, revision.Length))) & If(BuildInfo.BuildDate = "", "", " — " & BuildInfo.BuildDate)).Name = "BuildVersion"
        AddText(column, "Developed by Bohloney", 11, True)
        AddText(column, "VR with head tracking for F1 2020 (Steam, DirectX 12, version 1.0.75.9689). F12020VR is a fan project and is not affiliated with Codemasters, Electronic Arts or Formula One.")
        Dim links As New FlowLayoutPanel With {.AutoSize = True}
        Link(links, "Instructions", Sub() ShowInstructions())
        Link(links, "Open README", Sub() OpenReadme())
        Link(links, "Open logs", Sub() OpenFolder(Path.Combine(context.UserRoot, "logs")))
        column.Controls.Add(links)
        column.Controls.Add(BuildUpdates())
        Dim closeButton As New Button With {.Text = "Close", .AutoSize = True, .DialogResult = DialogResult.Cancel, .Name = "CloseAbout"}
        Dim footer As New FlowLayoutPanel With {.Dock = DockStyle.Bottom, .AutoSize = True, .FlowDirection = FlowDirection.RightToLeft, .Padding = New Padding(12)}
        footer.Controls.Add(closeButton) : CancelButton = closeButton
        Controls.Add(helpTabs)
        Controls.Add(footer)
        AddHandler aboutPage.SizeChanged, Sub()
                                              Dim width = Math.Max(120, aboutPage.ClientSize.Width - logo.Width - layout.Padding.Horizontal - Px(Me, 48))
                                              For Each item In column.Controls.OfType(Of Label)()
                                                  item.MaximumSize = New Size(width, 0)
                                              Next
                                              status.MaximumSize = New Size(width, 0)
                                          End Sub

        experimental.Checked = UpdatePreferences.Load(context).IncludeExperimentalReleases
        AddHandler experimental.CheckedChanged, Sub() ExperimentalChanged()
        AddHandler checkButton.Click, Async Sub() Await CheckUpdateAsync(False)
        AddHandler installButton.Click, Async Sub() Await InstallUpdateAsync()
        AddHandler rollbackButton.Click, Async Sub() Await CheckUpdateAsync(True)
        AddHandler notesButton.Click, Sub() If availableUpdate IsNot Nothing Then OpenUrl(availableUpdate.Page)
        If knownUpdate IsNot Nothing AndAlso (experimental.Checked OrElse Not knownUpdate.IsExperimental) Then
            availableUpdate = knownUpdate : DescribeUpdate()
        End If
        SetWorking(False)
    End Sub

    ' Help / About opens with all of the About page in view, without scrolling (the user's request, 2026-12-20). Once the
    ' window has its display's scale and is laid out, it grows by what the page's content overflows, up to the display's
    ' working area, and is centred on the launcher again. Opened on Instructions (a tab's link), it keeps its size.
    Protected Overrides Sub OnLoad(e As EventArgs)
        MyBase.OnLoad(e)
        FitAbout()
    End Sub

    Private Sub FitAbout()
        If helpTabs.SelectedTab IsNot aboutTab Then Return
        helpTabs.PerformLayout() : aboutTab.PerformLayout()
        Dim overflow = aboutContent.Height + aboutContent.Margin.Vertical - aboutTab.ClientSize.Height
        If overflow <= 0 Then Return
        Dim work = Screen.FromControl(Me).WorkingArea
        Height = Math.Min(Height + overflow, work.Height)
        If StartPosition <> FormStartPosition.CenterParent Then Return
        CenterToParent()
        Location = New Point(Math.Max(work.Left, Math.Min(Left, work.Right - Width)), Math.Max(work.Top, Math.Min(Top, work.Bottom - Height)))
    End Sub

    ' Version, status, the update buttons and the experimental opt-in, below the About links.
    Private Function BuildUpdates() As Control
        Dim updates As New FlowLayoutPanel With {.Name = "Updates", .AutoSize = True, .FlowDirection = FlowDirection.TopDown, .WrapContents = False, .Margin = New Padding(0, 8, 0, 0)}
        updates.Controls.Add(New Label With {.Text = "Updates", .AutoSize = True, .Font = New Font("Segoe UI", 11, FontStyle.Bold), .Margin = New Padding(0, 0, 0, 6)})
        updates.Controls.Add(New Label With {.Name = "InstalledVersion", .AutoSize = True, .Margin = New Padding(0), .Text = "Installed: F12020VR " & BuildInfo.Version & " (" & BuildInfo.Channel & ")"})
        status.Margin = New Padding(0, 6, 0, 6)
        updates.Controls.Add(status)
        Dim buttons As New FlowLayoutPanel With {.AutoSize = True, .AutoSizeMode = AutoSizeMode.GrowAndShrink, .WrapContents = True, .Margin = New Padding(0)}
        Dim releases As New LinkLabel With {.Name = "ReleasesLink", .Text = "Releases on GitHub", .AutoSize = True, .Margin = New Padding(8, 9, 0, 0)}
        AddHandler releases.LinkClicked, Sub() OpenUrl(UpdateService.Releases)
        downloadBar.Margin = New Padding(8, 10, 0, 0)
        buttons.Controls.AddRange({checkButton, installButton, notesButton, rollbackButton, releases, downloadBar})
        updates.Controls.Add(buttons) : updates.Controls.Add(experimental)
        Return updates
    End Function

    Public ReadOnly Property InstallerStarted As Boolean

    Private Shared Sub OpenUrl(url As String)
        Process.Start(New ProcessStartInfo(url) With {.UseShellExecute = True})?.Dispose()
    End Sub

    Private Sub SetWorking(value As Boolean)
        working = value
        checkButton.Enabled = Not value : experimental.Enabled = Not value : rollbackButton.Enabled = Not value
        notesButton.Enabled = Not value AndAlso availableUpdate IsNot Nothing
        installButton.Enabled = Not value AndAlso availableUpdate IsNot Nothing AndAlso availableUpdate.Download IsNot Nothing
    End Sub

    Private Sub ExperimentalChanged()
        If restoringPreference Then Return
        Try
            UpdatePreferences.Save(context, experimental.Checked)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            restoringPreference = True : experimental.Checked = Not experimental.Checked : restoringPreference = False
            status.Text = "Could not save the update preference: " & ex.Message
            Return
        End Try
        availableUpdate = Nothing : checkGeneration += 1 : SetWorking(False)
        status.Text = If(experimental.Checked, "Experimental releases are included. Check for updates to look for one.", "Only stable releases are offered.")
        RaiseEvent UpdatePreferenceChanged()
    End Sub

    Private Sub DescribeUpdate()
        If availableUpdate Is Nothing Then
            status.Text = "You have the latest " & If(experimental.Checked, "release", "stable release") & " (" & BuildInfo.Version & ")."
        ElseIf availableUpdate.Download Is Nothing Then
            status.Text = availableUpdate.Describe() & " is available, but without a verified installer. Open Release notes to install it manually."
        Else
            status.Text = availableUpdate.Describe() & " is available (" & Math.Ceiling(availableUpdate.Size / 1048576.0).ToString(Globalization.CultureInfo.InvariantCulture) & " MB)."
        End If
    End Sub

    ' Public so the launcher tests can drive it without clicking.
    Public Async Function CheckUpdateAsync(returnToStable As Boolean) As Task
        If working Then Return
        checkGeneration += 1
        Dim generation = checkGeneration
        availableUpdate = Nothing : SetWorking(True)
        status.Text = If(returnToStable, "Finding the latest stable release…", "Checking GitHub Releases…")
        Try
            Dim service As New UpdateService(client)
            Dim result As ReleaseUpdate
            If returnToStable Then
                result = Await service.CheckStableAsync(cancellation.Token)
            Else
                result = Await service.CheckAsync(BuildInfo.Version, experimental.Checked, cancellation.Token)
            End If
            If IsDisposed OrElse generation <> checkGeneration Then Return
            If Not returnToStable Then
                availableUpdate = result : DescribeUpdate()
            ElseIf result Is Nothing OrElse result.Download Is Nothing Then
                status.Text = "A verified stable installer is unavailable. Nothing was changed."
            ElseIf confirmRollback(result) Then
                Await InstallCoreAsync(result, True)
            Else
                status.Text = "Return to stable canceled. Nothing was changed."
            End If
        Catch ex As OperationCanceledException
            If Not IsDisposed AndAlso generation = checkGeneration Then status.Text = "The update check was canceled or timed out. Try again when you're online."
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is HttpRequestException OrElse TypeOf ex Is System.Text.Json.JsonException
            If Not IsDisposed AndAlso generation = checkGeneration Then status.Text = If(ex.Message = UpdateService.NoPublicReleases, ex.Message, "Could not check for updates: " & ex.Message)
        Finally
            If Not IsDisposed AndAlso generation = checkGeneration Then SetWorking(False)
        End Try
    End Function

    Public Async Function InstallUpdateAsync() As Task
        If working Then Return
        SetWorking(True)
        Try
            Await InstallCoreAsync(availableUpdate, False)
        Finally
            If Not IsDisposed Then SetWorking(False)
        End Try
    End Function

    Private Async Function InstallCoreAsync(target As ReleaseUpdate, rollback As Boolean) As Task
        If target Is Nothing OrElse target.Download Is Nothing Then Return
        If Not rollback AndAlso target.Version.CompareTo(ReleaseVersion.Parse(BuildInfo.Version)) <= 0 Then Return
        If target.IsExperimental AndAlso Not UpdatePreferences.Load(context).IncludeExperimentalReleases Then Return
        Dim blocked = sessionBlocker()
        If blocked <> "" Then
            status.Text = blocked
            Return
        End If
        downloadBar.Value = 0 : downloadBar.Visible = True
        Dim downloading = True
        Try
            context.RequireClosed()
            status.Text = "Downloading " & target.Describe() & "… Close this window to cancel."
            Dim reporter As New System.Progress(Of Integer)(Sub(value)
                                                                If IsDisposed OrElse Not downloading Then Return
                                                                downloadBar.Value = Math.Clamp(value, 0, 100)
                                                                If value = 100 Then status.Text = "Verifying the download… Close this window to cancel."
                                                            End Sub)
            Dim installer = Await New UpdateService(client).DownloadAsync(target, Path.Combine(context.UserRoot, "updates"), reporter, cancellation.Token)
            downloading = False
            status.Text = "Restoring original game files before setup…"
            Await UpdateService.PrepareInstallerAsync(context, cancellation.Token)
            If rollback Then UpdatePreferences.PrepareRollback(context)
            cancellation.Token.ThrowIfCancellationRequested()
            status.Text = "Opening setup… Windows may ask for administrator approval."
            startInstaller(UpdateService.InstallerStartInfo(installer, context.GameRoot))
            _InstallerStarted = True
            ' Setup waits until F12020VR has closed (Global\F12020VR.Session), so close the launcher too.
            Dim launcher = Owner
            Close()
            launcher?.Close()
        Catch ex As OperationCanceledException
            If Not IsDisposed Then status.Text = "The update was canceled or timed out. Setup was not started."
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is HttpRequestException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is System.ComponentModel.Win32Exception OrElse TypeOf ex Is InvalidOperationException
            If Not IsDisposed Then status.Text = "The update could not start: " & ex.Message
        Finally
            downloading = False
            If Not IsDisposed Then downloadBar.Visible = False
        End Try
    End Function

    Protected Overrides Sub OnFormClosing(e As FormClosingEventArgs)
        If Not resourcesDisposed Then cancellation.Cancel()
        MyBase.OnFormClosing(e)
    End Sub

    ' Closing a window shown without ShowDialog already disposes it; a later Dispose must be harmless.
    Private resourcesDisposed As Boolean
    Protected Overrides Sub Dispose(disposing As Boolean)
        If disposing AndAlso Not resourcesDisposed Then
            resourcesDisposed = True
            cancellation.Cancel() : cancellation.Dispose()
            If ownsClient Then client.Dispose()
        End If
        MyBase.Dispose(disposing)
    End Sub

    Private Shared Function AddText(parent As Control, text As String, Optional size As Single = 10, Optional bold As Boolean = False) As Label
        Dim label As New Label With {.Text = text, .AutoSize = True, .MaximumSize = New Size(480, 0), .Margin = New Padding(0, 0, 0, 12), .Font = New Font("Segoe UI", size, If(bold, FontStyle.Bold, FontStyle.Regular))}
        parent.Controls.Add(label) : Return label
    End Function

    Private Sub Link(panel As FlowLayoutPanel, text As String, action As Action)
        Dim button As New Button With {.Text = text, .AutoSize = True}
        AddHandler button.Click, Sub()
                                     Try
                                         action()
                                     Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is System.ComponentModel.Win32Exception OrElse TypeOf ex Is UnauthorizedAccessException
                                         MessageBox.Show(Me, ex.Message, "F12020VR", MessageBoxButtons.OK, MessageBoxIcon.Error)
                                     End Try
                                 End Sub
        panel.Controls.Add(button)
    End Sub

    Public Sub ShowInstructions(Optional topic As String = HelpStart)
        helpTabs.SelectedIndex = 1
        instructions.ShowTopic(topic)
    End Sub

    Private Sub OpenReadme()
        Dim readme = Path.Combine(context.PackageRoot, "README.md")
        If Not File.Exists(readme) Then Throw New IOException("README.md is not in this F12020VR folder.")
        Dim start As New ProcessStartInfo("notepad.exe") With {.UseShellExecute = False}
        start.ArgumentList.Add(readme)
        Process.Start(start)?.Dispose()
    End Sub

    Public Shared Sub OpenFolder(folder As String)
        Directory.CreateDirectory(folder)
        Process.Start(New ProcessStartInfo("explorer.exe", """" & folder & """") With {.UseShellExecute = False})?.Dispose()
    End Sub
End Class

' The logo (logo.png in the project root, scaled for the launcher) and the icon, both embedded.
Public NotInheritable Class LauncherArt
    Private Shared logoImage As Image

    Public Shared Function Logo() As Image
        If logoImage Is Nothing Then
            Using stream = GetType(LauncherArt).Assembly.GetManifestResourceStream("F12020VR.png")
                If stream Is Nothing Then Return Nothing
                ' Image.FromStream needs its stream for the image's lifetime; a copy does not.
                Using loaded = Image.FromStream(stream)
                    logoImage = New Bitmap(loaded)
                End Using
            End Using
        End If
        Return logoImage
    End Function

    Public Shared Function AppIcon() As Icon
        Using stream = GetType(LauncherArt).Assembly.GetManifestResourceStream("F12020VR.ico")
            If stream Is Nothing Then Return Nothing
            Using loaded As New Icon(stream)
                Return DirectCast(loaded.Clone(), Icon)
            End Using
        End Using
    End Function
End Class
