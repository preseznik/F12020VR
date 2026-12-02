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

    Public Shared ReadOnly Topics As IReadOnlyList(Of HelpTopic) = {
        New HelpTopic("Getting started", "F12020VR runs the Steam version of F1 2020 (DirectX 12) with VR support. Keep the launcher in the F12020VR folder that Setup created inside the F1 2020 folder." & Environment.NewLine & Environment.NewLine &
            "Launch starts the unmodified game. Launch VR checks your VR runtime and headset, puts F12020VR's files in place for this one session, starts F1 2020 in a window and restores the original files as soon as the game closes."),
        MainForm.ViewsTopic(),
        New HelpTopic("What this build does", "This is an Experimental build. F12020VR runs F1 2020's DirectX 12 version, which loads races with current NVIDIA drivers. Launch VR shows the race in head-tracked 3D: the game renders one eye per frame at your headset's resolution times the 3D render scale. Menus and loading screens appear on a flat screen in front of you; the recenter key (F11 unless you change it on the Controls tab) centres the view. The game keeps running when its window is not in focus." & Environment.NewLine & Environment.NewLine &
            "Known limits: the HUD is drawn flat in both eyes, and a high render scale costs frame rate. Use the game's keyboard, controller or wheel as usual."),
        New HelpTopic("Settings profiles and defaults", "Settings > Settings profiles keeps named presets of your 3D, graphics and quality, VR screen, recenter and Toggle VR key, startup, appearance and logging choices for this installation. Save as new profile and Overwrite profile store the current controls in a profile without saving the launcher's settings; Load copies a profile into the controls and asks before replacing unsaved changes. Import adds a profile file without loading it, and Export writes the selected one. Your seat, HUD placement, controller buttons, game saves and local paths are never in a profile." & Environment.NewLine & Environment.NewLine &
            "Settings > Launcher preferences > Restore launcher defaults puts every launcher choice back to its default; the VR runtime locations and your seat position are kept. Like loading a profile, it changes only the controls: nothing is saved until Save settings or Launch VR."),
        New HelpTopic("Updates", "F12020VR checks GitHub Releases when it opens and shows Update available when there is a newer version; Help / About downloads it, checks it against GitHub's checksum and runs Setup." & Environment.NewLine & Environment.NewLine &
            "F12020VR starts in the Experimental ring: Experimental builds receive Experimental releases (Include experimental releases). Stable builds receive only Stable ones. Return to stable installs the newest Stable release after backing up your launcher preferences."),
        New HelpTopic("Restoring files", "During a VR session F12020VR changes two files: it places its dxgi.dll in the F1 2020 folder and switches the game to a window in hardware_settings_config.xml (in 3D also at the headset's resolution, with anti-aliasing, motion blur and dynamic resolution off). Both are recorded before they change." & Environment.NewLine & Environment.NewLine &
            "When the game closes they are put back. If the PC or the launcher stopped during a session, the launcher restores them the next time it opens, or choose Restore original files. Settings you changed in the game during the session are kept."),
        New HelpTopic("Logs", "Open logs shows one folder per VR session: session.txt (runtime, headset, window size) and, with diagnostic logging on, the renderer's native log. Include the session's folder when you report a problem.")}

    Public Sub New(value As InstallContext, Optional knownUpdate As ReleaseUpdate = Nothing, Optional updateClient As HttpClient = Nothing,
                   Optional blocker As Func(Of String) = Nothing, Optional installerStarter As Action(Of ProcessStartInfo) = Nothing,
                   Optional rollbackConfirmation As Func(Of ReleaseUpdate, Boolean) = Nothing)
        context = value
        ownsClient = updateClient Is Nothing
        client = If(updateClient, UpdateService.CreateClient())
        sessionBlocker = If(blocker, New Func(Of String)(Function() ""))
        startInstaller = If(installerStarter, New Action(Of ProcessStartInfo)(Sub(start) Process.Start(start)?.Dispose()))
        confirmRollback = If(rollbackConfirmation, New Func(Of ReleaseUpdate, Boolean)(
            Function(target) MessageBox.Show(Me, "Installed: " & BuildInfo.Version & " (Experimental)" & vbCrLf & "Stable: " & target.Version.Text & vbCrLf & vbCrLf &
                "Install the stable release? Your launcher preferences are backed up first and experimental updates are turned off.",
                "Return to stable", MessageBoxButtons.OKCancel, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) = DialogResult.OK))
        instructions = New InstructionsView(Topics, "Getting started")
        Text = "F12020VR — Help / About"
        Icon = LauncherArt.AppIcon()
        Font = New Font("Segoe UI", 10)
        AutoScaleMode = AutoScaleMode.Dpi
        ClientSize = New Size(760, 620) : MinimumSize = New Size(520, 480)
        StartPosition = FormStartPosition.CenterParent
        ShowInTaskbar = False : MinimizeBox = False : MaximizeBox = True
        Dim aboutPage As New TabPage("About") With {.UseVisualStyleBackColor = False, .BackColor = BackColor, .AutoScroll = True}
        Dim instructionsPage As New TabPage("Instructions") With {.UseVisualStyleBackColor = False, .BackColor = BackColor, .Padding = New Padding(16)}
        helpTabs.TabPages.AddRange({aboutPage, instructionsPage})
        instructions.Dock = DockStyle.Fill
        instructionsPage.Controls.Add(instructions)
        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Top, .AutoSize = True, .Padding = New Padding(20), .ColumnCount = 2}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        aboutPage.Controls.Add(layout)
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

    Public Sub ShowInstructions(Optional topic As String = "Getting started")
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
