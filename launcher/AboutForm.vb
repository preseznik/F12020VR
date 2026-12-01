Imports System.Drawing
Imports System.Windows.Forms

' Help / About, after DiRT2VR launcher/AboutForm.vb (05d3cf9): the logo, version, channel and build, and the
' instructions. Update checks join it when F12020VR has a releases page.
Public Class AboutForm
    Inherits LauncherForm
    Private ReadOnly context As InstallContext
    Private ReadOnly helpTabs As New ModernTabs With {.Dock = DockStyle.Fill, .Name = "HelpTabs"}
    Private ReadOnly instructions As InstructionsView

    Public Shared ReadOnly Topics As IReadOnlyList(Of HelpTopic) = {
        New HelpTopic("Getting started", "F12020VR runs the Steam version of F1 2020 (DirectX 12) with VR support. Keep the launcher in the F12020VR folder that Setup created inside the F1 2020 folder." & Environment.NewLine & Environment.NewLine &
            "Launch starts the unmodified game. Launch VR checks your VR runtime and headset, puts F12020VR's files in place for this one session, starts F1 2020 in a window and restores the original files as soon as the game closes."),
        New HelpTopic("What this build does", "This is an early build. F12020VR now runs F1 2020's DirectX 12 version, which loads races with current NVIDIA drivers (the DirectX 11 one stops while loading a track). Launch VR starts it with F12020VR loaded; the game keeps running when its window is not in focus. The headset picture for DirectX 12 follows in the next builds." & Environment.NewLine & Environment.NewLine &
            "The cockpit in 3D with head tracking comes in the next builds. Use the game's keyboard, controller or wheel as usual."),
        New HelpTopic("Restoring files", "During a VR session F12020VR changes two files: it places its d3d11.dll in the F1 2020 folder and switches the game to a window in hardware_settings_config.xml. Both are recorded before they change." & Environment.NewLine & Environment.NewLine &
            "When the game closes they are put back. If the PC or the launcher stopped during a session, the launcher restores them the next time it opens, or choose Restore original files. Settings you changed in the game during the session are kept."),
        New HelpTopic("Logs", "Open logs shows one folder per VR session: session.txt (runtime, headset, window size) and, with diagnostic logging on, the renderer's native log. Include the session's folder when you report a problem.")}

    Public Sub New(value As InstallContext)
        context = value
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
        Dim closeButton As New Button With {.Text = "Close", .AutoSize = True, .DialogResult = DialogResult.Cancel, .Name = "CloseAbout"}
        Dim footer As New FlowLayoutPanel With {.Dock = DockStyle.Bottom, .AutoSize = True, .FlowDirection = FlowDirection.RightToLeft, .Padding = New Padding(12)}
        footer.Controls.Add(closeButton) : CancelButton = closeButton
        Controls.Add(helpTabs)
        Controls.Add(footer)
        AddHandler aboutPage.SizeChanged, Sub()
                                              For Each item In column.Controls.OfType(Of Label)()
                                                  item.MaximumSize = New Size(Math.Max(120, aboutPage.ClientSize.Width - logo.Width - layout.Padding.Horizontal - Px(Me, 48)), 0)
                                              Next
                                          End Sub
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
