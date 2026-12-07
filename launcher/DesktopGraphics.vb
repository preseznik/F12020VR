Imports System.Windows.Forms

' Graphics > Desktop (the sister mods' desktop graphics, ProJict request 2026-12-03): F1 2020's display, anti-aliasing and
' quality options for a normal Launch, set in the launcher instead of the game's menus. Like Launch VR's changes they
' are written into hardware_settings_config.xml for the session (journaled) and the player's own come back when the
' game closes. "game" keeps the game's own setting.
Public NotInheritable Class DesktopGraphics
    Private Sub New()
    End Sub

    ' hardware_settings_config.xml <resolution displayMode>: 0 windowed, 1 fullscreen, 2 windowed fullscreen.
    Public Shared ReadOnly DisplayModes As (Id As String, Label As String, Value As String)() = {
        ("game", "Game setting", ""), ("fullscreen", "Fullscreen", "1"), ("borderless", "Borderless window (windowed fullscreen)", "2"), ("windowed", "Window", "0")}
    Public Shared ReadOnly VSyncModes As (Id As String, Label As String)() = {("game", "Game setting"), ("on", "On"), ("off", "Off")}
    ' F1 2020's anti-aliasing modes (the game names them off, taa, taa_checkerboard, cmaa, dlss, taa_cas and
    ' taa_cas_upscale at RVA 223c10) as the settings file's flags. The two FidelityFX CAS modes are TAA with <antialiasing
    ' cas>: 1 sharpens at full resolution, 3 renders at 80 % (up to 1080p), 75 % or 67 % (4K) and upscales
    ' (docs/research/graphics-options.md).
    Public Shared ReadOnly AntiAliasingModes As (Id As String, Label As String)() = {
        ("game", "Game setting"), ("off", "Off"), ("taa", "TAA"), ("taa_checkerboard", "TAA and checkerboard"), ("cmaa2", "CMAA2"), ("dlss", "DLSS (NVIDIA RTX)"),
        ("taa_cas", "TAA and FidelityFX sharpening"), ("taa_cas_upscale", "TAA and FidelityFX upscaling")}
    ' <antialiasing cas> per mode.
    Public Shared Function CasValue(mode As String) As String
        Return If(mode = "taa_cas", "1", If(mode = "taa_cas_upscale", "3", "0"))
    End Function
    ' Common 16:9 sizes; the launcher adds the monitor's own.
    Public Shared ReadOnly Resolutions As (Width As Integer, Height As Integer)() = {(1280, 720), (1600, 900), (1920, 1080), (2560, 1440), (3440, 1440), (3840, 2160)}

    Public Shared Sub Validate(settings As LauncherSettings)
        If Not DisplayModes.Any(Function(m) m.Id = settings.DesktopDisplayMode) Then Throw New IOException("Choose one of the listed display modes.")
        If Not VSyncModes.Any(Function(m) m.Id = settings.DesktopVSync) Then Throw New IOException("Choose Game setting, On or Off for VSync.")
        If Not AntiAliasingModes.Any(Function(m) m.Id = settings.DesktopAntiAliasing) Then Throw New IOException("Choose one of the listed anti-aliasing modes.")
        If settings.DesktopResolution <> "game" AndAlso Not ParseResolution(settings.DesktopResolution).HasValue Then Throw New IOException("Choose a resolution from 640 x 480 to 7680 x 4320.")
        settings.DesktopGraphicsQuality = GraphicsCatalog.Current.Normalize(If(settings.DesktopGraphicsQuality, New Dictionary(Of String, String)))
    End Sub

    Public Shared Function ParseResolution(value As String) As (Width As Integer, Height As Integer)?
        Dim match = System.Text.RegularExpressions.Regex.Match(If(value, ""), "\A(\d{3,4})x(\d{3,4})\z")
        If Not match.Success Then Return Nothing
        Dim width = Integer.Parse(match.Groups(1).Value, Globalization.CultureInfo.InvariantCulture), height = Integer.Parse(match.Groups(2).Value, Globalization.CultureInfo.InvariantCulture)
        If width < 640 OrElse width > 7680 OrElse height < 480 OrElse height > 4320 Then Return Nothing
        Return (width, height)
    End Function

    ' Whether a normal Launch has anything here to apply.
    Public Shared Function Changed(settings As LauncherSettings) As Boolean
        Return settings.DesktopDisplayMode <> "game" OrElse settings.DesktopResolution <> "game" OrElse settings.DesktopVSync <> "game" OrElse
               settings.DesktopAntiAliasing <> "game" OrElse (settings.DesktopGraphicsQuality IsNot Nothing AndAlso settings.DesktopGraphicsQuality.Count > 0)
    End Function

    ' The settings file's changes for a normal Launch: the quality choices first, then the display and anti-aliasing.
    Public Shared Function Changes(settings As LauncherSettings) As IReadOnlyList(Of GraphicsChange)
        Dim result As New List(Of GraphicsChange)(GraphicsCatalog.Current.Changes(If(settings.DesktopGraphicsQuality, New Dictionary(Of String, String))))
        Dim mode = DisplayModes.FirstOrDefault(Function(m) m.Id = settings.DesktopDisplayMode)
        If mode.Value IsNot Nothing AndAlso mode.Value <> "" Then result.Add(SessionFiles.Change("graphics_card/resolution", "displayMode", mode.Value))
        Dim size = ParseResolution(settings.DesktopResolution)
        If size.HasValue Then
            result.Add(SessionFiles.Change("graphics_card/resolution", "width", size.Value.Width.ToString(Globalization.CultureInfo.InvariantCulture)))
            result.Add(SessionFiles.Change("graphics_card/resolution", "height", size.Value.Height.ToString(Globalization.CultureInfo.InvariantCulture)))
        End If
        If settings.DesktopVSync <> "game" Then result.Add(SessionFiles.Change("graphics_card/resolution", "vsync", If(settings.DesktopVSync = "on", "true", "false")))
        If settings.DesktopAntiAliasing <> "game" Then
            Dim aa = settings.DesktopAntiAliasing
            result.AddRange({SessionFiles.Change("antialiasing", "taa", If(aa = "cmaa2" OrElse aa = "off", "false", "true")),
                             SessionFiles.Change("antialiasing", "checkerboard", If(aa = "taa_checkerboard", "true", "false")),
                             SessionFiles.Change("antialiasing", "cmaa2", If(aa = "cmaa2", "true", "false")),
                             SessionFiles.Change("antialiasing", "dlss", If(aa = "dlss", "true", "false")),
                             SessionFiles.Change("antialiasing", "cas", CasValue(aa))})
        End If
        Return SessionFiles.Merge(result)
    End Function

    ' session.txt's line.
    Public Shared Function Describe(settings As LauncherSettings) As String
        Return "display=" & settings.DesktopDisplayMode & " resolution=" & settings.DesktopResolution & " vsync=" & settings.DesktopVSync &
               " aa=" & settings.DesktopAntiAliasing & " quality=" & GraphicsCatalog.Current.Format(If(settings.DesktopGraphicsQuality, New Dictionary(Of String, String)))
    End Function
End Class
