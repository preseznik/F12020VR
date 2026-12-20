Imports System.Security.Cryptography
Imports System.Text
Imports System.Text.Json
Imports System.Text.RegularExpressions
Imports Microsoft.Win32

Public Module SafeFiles
    Public ReadOnly JsonOptions As New JsonSerializerOptions With {.WriteIndented = True, .PropertyNameCaseInsensitive = True}

    Public Sub NoLinks(path As String)
        Dim current = IO.Path.GetFullPath(path)
        Do While Not String.IsNullOrEmpty(current)
            Try
                If (File.GetAttributes(current) And FileAttributes.ReparsePoint) <> 0 Then Throw New IOException("Linked paths are not supported: " & current)
            Catch ex As FileNotFoundException
                ' A new leaf is expected; its existing parents must still be checked.
            Catch ex As DirectoryNotFoundException
            End Try
            current = IO.Path.GetDirectoryName(current)
        Loop
    End Sub

    Public Function Hash(path As String) As String
        Using stream = File.OpenRead(path)
            Return Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant()
        End Using
    End Function

    Public Function HashBytes(bytes As Byte()) As String
        Return Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant()
    End Function

    Public Function IsReadOnly(path As String) As Boolean
        Return (File.GetAttributes(path) And FileAttributes.ReadOnly) <> 0
    End Function

    Public Sub SetReadOnly(path As String, value As Boolean)
        Dim attributes = File.GetAttributes(path)
        Dim updated = If(value, attributes Or FileAttributes.ReadOnly, attributes And Not FileAttributes.ReadOnly)
        If updated <> attributes Then File.SetAttributes(path, updated)
    End Sub

    ' Attributes that SetFileAttributes accepts; the replacement keeps these from the file it replaces.
    Private Const CopiedAttributes As FileAttributes = FileAttributes.ReadOnly Or FileAttributes.Hidden Or FileAttributes.System Or FileAttributes.Archive Or FileAttributes.NotContentIndexed

    ' Replacing a file keeps its attributes. Players make game settings read-only on
    ' purpose, and Windows refuses to replace a read-only file even for administrators,
    ' so the flag is lifted only for the rename and is back afterwards (adapted from DiRT2VR).
    Public Sub WriteAtomic(path As String, bytes As Byte())
        NoLinks(path)
        Directory.CreateDirectory(IO.Path.GetDirectoryName(IO.Path.GetFullPath(path)))
        Dim temporary = path & "." & Guid.NewGuid().ToString("N") & ".tmp"
        Try
            Using stream As New FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None)
                stream.Write(bytes) : stream.Flush(True)
            End Using
            Dim existing = File.Exists(path)
            Dim wasReadOnly = existing AndAlso IsReadOnly(path)
            If existing Then
                Dim kept = File.GetAttributes(path) And CopiedAttributes
                File.SetAttributes(temporary, If(kept = 0, FileAttributes.Normal, kept))
            End If
            If wasReadOnly Then SetReadOnly(path, False)
            Try
                File.Move(temporary, path, True)
            Finally
                If wasReadOnly AndAlso File.Exists(path) Then SetReadOnly(path, True)
            End Try
        Finally
            If File.Exists(temporary) Then SetReadOnly(temporary, False) : File.Delete(temporary)
        End Try
    End Sub

    Public Sub SaveJson(Of T)(path As String, value As T)
        WriteAtomic(path, JsonSerializer.SerializeToUtf8Bytes(value, JsonOptions))
    End Sub

    Public Function ReadJson(Of T)(path As String) As T
        NoLinks(path)
        If New FileInfo(path).Length > 1024 * 1024 Then Throw New IOException("Data file is too large: " & path)
        Dim bytes = File.ReadAllBytes(path)
        ' Windows PowerShell 5.1 writes this prefix for -Encoding utf8.
        ' System.Text.Json's byte overload expects the JSON itself, without BOM.
        If bytes.Length >= 3 AndAlso bytes(0) = &HEF AndAlso bytes(1) = &HBB AndAlso bytes(2) = &HBF Then bytes = bytes.Skip(3).ToArray()
        Dim value = JsonSerializer.Deserialize(Of T)(bytes, JsonOptions)
        If value Is Nothing Then Throw New IOException("Empty data file: " & path)
        Return value
    End Function
End Module

' F1 2020 Steam build 6711724. Adapted from DIRT3VR launcher/Core.vb (0bb2fdf): SafeFiles is unchanged;
' the install context, settings and discovery keep DIRT3VR's shape with DiRT 3's game, direct practice,
' graphics, seat and post-effect settings removed until F1 2020's own are researched.
Public Class InstallContext
    ' F1_2020.exe (DX11) 1.0.75.9689. VR needs the DX11 executable: F1_2020_dx12.exe never loads d3d11.dll.
    Public Const SupportedHash As String = "c3b62b2f256645a3db7e4b1e5c7f384df2f6c86619aa2d1705ba9d4ea9760e97"
    Public Const Dx12Hash As String = "5fd6ac64158a5ffd2d001a4238365e4ac3749a496f150e42feea236dad1ee89d"
    Public Const SteamAppId As String = "1080110"
    Public Const ExecutableName As String = "F1_2020.exe"
    Public Const Dx12ExecutableName As String = "F1_2020_dx12.exe"
    Public ReadOnly GameRoot As String
    Public ReadOnly UserRoot As String
    Public ReadOnly GraphicsPath As String
    Public ReadOnly PackageRoot As String
    Public ReadOnly Id As String

    Public Sub New(root As String, Optional userBase As String = Nothing, Optional graphics As String = Nothing, Optional package As String = Nothing)
        If String.IsNullOrWhiteSpace(root) OrElse Not Path.IsPathFullyQualified(root) Then Throw New ArgumentException("Select an absolute game folder.")
        If userBase IsNot Nothing AndAlso Not Path.IsPathFullyQualified(userBase) Then Throw New ArgumentException("The user data folder must be absolute.")
        If graphics IsNot Nothing AndAlso Not Path.IsPathFullyQualified(graphics) Then Throw New ArgumentException("The graphics file path must be absolute.")
        GameRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(root))
        Id = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(GameRoot.ToUpperInvariant()))).Substring(0, 24)
        UserRoot = Path.Combine(If(userBase, Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "F12020VR")), Id)
        ' Expected from the executable's strings and the EGO games before it; confirmed by the first run (ProJict 45ca2a6d).
        GraphicsPath = If(graphics, Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "My Games\F1 2020\hardwaresettings\hardware_settings_config.xml"))
        PackageRoot = Path.GetFullPath(If(package, AppContext.BaseDirectory))
    End Sub

    Public ReadOnly Property PreferencesPath As String
        Get
            Return Path.Combine(UserRoot, "settings.json")
        End Get
    End Property

    Public ReadOnly Property DiagnosticsPath As String
        Get
            Return Path.Combine(UserRoot, "diagnostics", "latest.json")
        End Get
    End Property

    Public Const UnsupportedGame As String = "This F1_2020.exe is not supported: F12020VR needs the current Steam version of F1 2020 (version 1.0.75.9689, Steam build 6711724). Open F1 2020 in Steam → Properties → Installed Files → Verify integrity of game files, then try again. No game files were changed."

    ' Why folder can't be the game folder, or "" (Settings > Paths and runtime > Choose game folder…).
    Public Shared Function FolderProblem(folder As String) As String
        Try
            Dim candidate As New InstallContext(folder)
            If Not File.Exists(Path.Combine(candidate.GameRoot, Dx12ExecutableName)) Then Return "F1 2020 isn't in that folder (no " & Dx12ExecutableName & "). In Steam, F1 2020 → Manage → Browse local files shows the right one."
            candidate.ValidateGame()
            Return ""
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is ArgumentException OrElse TypeOf ex Is UnauthorizedAccessException
            Return ex.Message
        End Try
    End Function

    ' Both executables of Steam build 6711724: F1_2020_dx12.exe runs play and VR, F1_2020.exe (DX11) the camera research.
    Public Sub ValidateGame()
        SafeFiles.NoLinks(GameRoot)
        For Each item In {(ExecutableName, SupportedHash), (Dx12ExecutableName, Dx12Hash)}
            Dim executable = Path.Combine(GameRoot, item.Item1)
            SafeFiles.NoLinks(executable)
            If Not File.Exists(executable) Then Throw New IOException(item.Item1 & " was not found. Select the F1 2020 game folder.")
            If SafeFiles.Hash(executable) <> item.Item2 Then Throw New IOException(UnsupportedGame.Replace("This F1_2020.exe", "This " & item.Item1))
        Next
    End Sub

    ' The refusal names the processes it found. Both executables count: either one holds the game's files.
    Public Sub RequireClosed()
        Dim running = GameProcessIds.Invoke()
        If running.Length > 0 Then Throw New IOException("Close F1 2020 before launching again or restoring files. Still running: " & String.Join(", ", running.Select(Function(id) "F1 2020 (process " & id.ToString(Globalization.CultureInfo.InvariantCulture) & ")")) & ".")
    End Sub

    Public Shared Function GameRunning() As Boolean
        Return GameProcessIds.Invoke().Length > 0
    End Function

    ' The IDs of the running F1 2020 processes (DX11 or DX12); tests may replace it.
    Public Shared Property GameProcessIds As Func(Of Integer()) = AddressOf ListGameProcesses

    Private Shared Function ListGameProcesses() As Integer()
        Dim games = Process.GetProcessesByName("F1_2020").Concat(Process.GetProcessesByName("F1_2020_dx12")).ToArray()
        Try
            Return games.Select(Function(game) game.Id).ToArray()
        Finally
            For Each game In games
                game.Dispose()
            Next
        End Try
    End Function

    ' How long the restore after a session waits for other F1 2020 processes to close.
    Public Shared ReadOnly CloseGrace As TimeSpan = TimeSpan.FromSeconds(30)

    ' After the session's game has exited, before its files are restored: waits up to timeout for every F1 2020
    ' process to be gone. Returns whether none is left.
    Public Shared Async Function WaitUntilClosedAsync(timeout As TimeSpan, Optional interval As TimeSpan? = Nothing) As Task(Of Boolean)
        Dim waited = Stopwatch.StartNew()
        While GameRunning()
            If waited.Elapsed >= timeout Then Return False
            Await Task.Delay(If(interval, TimeSpan.FromMilliseconds(500)))
        End While
        Return True
    End Function
End Class

Public Class LauncherSettings
    Public Property Version As Integer = 1
    Public Property ModernInterface As Boolean = True
    ' Settings > Launcher preferences > Tutorial: the full explanation under every option (TutorialNote), off by default.
    Public Property Tutorial As Boolean
    Public Property RuntimeMode As String = "system" ' New installs follow the PC's active OpenXR runtime (DIRT3VR #07626461).
    Public Property SteamRuntimeManifest As String = ""
    Public Property VdxrRuntimeManifest As String = ""
    ' "Other OpenXR runtime": a 64-bit OpenXR runtime manifest the player browsed to, for headsets with their own runtime.
    Public Property OtherRuntimeManifest As String = ""
    Public Property DiagnosticLogging As Boolean = False
    ' Settings > Diagnostics > FPS, GPU + CPU usage (GRID Autosport VR's performance display): a small strip in 3D with the
    ' frame rate against the headset's, the GPU's load and the CPU's, below the view ("follow") or below the HUD's place ("fixed").
    Public Shared ReadOnly PerformanceDisplays As String() = {"off", "follow", "fixed"}
    Public Property PerformanceDisplay As String = "off"
    Public Property VrRenderScale As Integer = 100
    ' The render scales the launcher offers; the headset's own maximum still applies (HeadsetResolution.EffectiveScale).
    Public Shared ReadOnly VrRenderScales As Integer() = {50, 60, 70, 80, 90, 100, 120, 150}
    ' Graphics > VR rendering > Upscaling (docs/research/fsr-upscaling.md): below 100 %, AMD FidelityFX Super Resolution 1
    ' upscales and sharpens each eye's frame to the 100 % size before the headset gets it, instead of the runtime's
    ' plain stretch.
    Public Property VrUpscale As Boolean
    ' Head-tracked 3D for the main view (races, replays); menus and loading screens use the flat virtual screen. The
    ' game then renders at the headset's per-eye size times the render scale instead of the window size below.
    Public Property VrStereo As Boolean = True
    ' Per-part 3D (ProJict 0e7d894a, DiRT2VR's toggles): the nose and chase cameras and replays' TV cameras are 3D too
    ' unless the player keeps them flat. The cockpit and T-cam follow VrStereo (src/cockpit_vr.cpp tells them apart).
    Public Property Vr3dCarViews As Boolean = True
    Public Property Vr3dCinematic As Boolean = True
    ' Steady camera in VR (ProJict 463ba39c, DIRT3VR's CockpitSteady): F1 2020's own camera movement (G-force push and
    ' tilt, rotation lag, cornering roll, look to apex) and shakes off in VR sessions (src/steady_camera.h).
    Public Property VrSteadyCamera As Boolean = True
    ' Controls > Driving > Cockpit steering wheel (ProJict 717c3ff5, src/cockpit_wheel.h), VR sessions: "game" (F1 2020
    ' turns the cockpit wheel 180° each way at full steering, whatever the real wheel's rotation) or "follow" (the wheel
    ' and the driver's hands turn degree for degree with the real wheel up to the game's 180°, then stay there).
    ' WheelRotation is the real wheel's rotation lock to lock: the player's rig, so Defaults keep it and settings profiles
    ' leave it out.
    Public Shared ReadOnly CockpitWheels As String() = {"game", "follow"}
    Public Const MinWheelRotation As Integer = 180
    Public Const MaxWheelRotation As Integer = 2520
    Public Property CockpitWheel As String = "game"
    Public Property WheelRotation As Integer = 900

    ' Controls > Driving > Controller rumble (ProJict 782d9df5, DIRT3VR's; RumbleLaunch, src/rumble.h): the strength of
    ' F1 2020's own Xbox controller rumble, 100-400% in 10% steps (100 = the game's own), and engine and braking rumble
    ' the game doesn't have, 0-100% in 5% steps (0 = off). On by default; an invalid saved value falls back to its
    ' default. Controller preferences, so settings profiles keep the local values.
    Public Const DefaultRumbleStrength As Integer = 300
    Public Const DefaultRumbleEngine As Integer = 40
    Public Const DefaultRumbleBraking As Integer = 60
    Public Property RumbleStrength As Integer = DefaultRumbleStrength
    Public Property RumbleEngine As Integer = DefaultRumbleEngine
    Public Property RumbleBraking As Integer = DefaultRumbleBraking

    ' F12020VR_WHEEL_ROTATION for the game: the rotation with Follow, "" for the game's own wheel.
    Public Function WheelRotationEnvironment() As String
        Return If(CockpitWheel = "follow", WheelRotation.ToString(Globalization.CultureInfo.InvariantCulture), "")
    End Function

    ' F12020VR_FLAT_VIEWS: the parts kept on the flat screen ("" for none).
    Public Function FlatViewsEnvironment() As String
        Dim parts As New List(Of String)
        If Not Vr3dCarViews Then parts.Add("car")
        If Not Vr3dCinematic Then parts.Add("cinematic")
        Return String.Join(",", parts)
    End Function
    ' The HUD panel in 3D (GRIDAUTOSPORTVR's settings, src/hud_placement.h): follow the view or stay where the player
    ' recentered; distance 15-2000 cm, size 10-200 % (100 %: as wide as it is far away), sideways and height in cm.
    Public Property HudFollow As Boolean
    Public Property HudDistanceCm As Integer = 100
    Public Property HudSize As Integer = 100
    Public Property HudRight As Integer
    Public Property HudUp As Integer

    ' Graphics > VR screen: the flat virtual screen (menus, loading screens, Toggle VR) 1.5-6 m away in 0.5 m steps (GRID
    ' Autosport VR's range) and 50-200 % of that distance wide in 10 % steps, like the HUD's size. 3 m at 100 % is the
    ' renderer's own default (src/screen_settings.h Placement).
    Public Const MinScreenDistanceCm As Integer = 150
    Public Const MaxScreenDistanceCm As Integer = 600
    Public Const MinScreenSize As Integer = 50
    Public Const MaxScreenSize As Integer = 200
    Public Property VrScreenDistanceCm As Integer = 300
    Public Property VrScreenSize As Integer = 100

    ' F12020VR_SCREEN for the game: "width distance" in metres, invariant format.
    Public Function ScreenEnvironment() As String
        Return String.Format(Globalization.CultureInfo.InvariantCulture, "{0:0.00} {1:0.00}", VrScreenDistanceCm * VrScreenSize / 10000.0, VrScreenDistanceCm / 100.0)
    End Function

    ' F12020VR_HUD for the game: "follow distance size right up", invariant format.
    Public Function HudEnvironment() As String
        Return String.Format(Globalization.CultureInfo.InvariantCulture, "{0} {1:0.00} {2} {3} {4}", If(HudFollow, 1, 0), HudDistanceCm / 100.0, HudSize, HudRight, HudUp)
    End Function
    ' The seat in 3D (the in-game menu's Seat page, src/vr_menu.h): millimetres right / up / forward of the tracked
    ' head, each within 500.
    Public Const SeatLimitMm As Integer = 500
    Public Property SeatRightMm As Integer
    Public Property SeatUpMm As Integer
    Public Property SeatForwardMm As Integer

    ' F12020VR_SEAT for the game: "right up forward".
    Public Function SeatEnvironment() As String
        Return String.Format(Globalization.CultureInfo.InvariantCulture, "{0} {1} {2}", SeatRightMm, SeatUpMm, SeatForwardMm)
    End Function

    ' What the in-game menu saved (seat.txt and hud.txt in the user folder, written by the game when the player saves
    ' the panel) replaces these settings. Each file is removed once read, a malformed one too. True when a value changed.
    Public Function ImportMenuFiles(context As InstallContext) As Boolean
        Dim changed = False
        Dim invariant = Globalization.CultureInfo.InvariantCulture
        Dim seatPath = Path.Combine(context.UserRoot, "seat.txt")
        Dim seatParts = ReadMenuFile(seatPath)
        If seatParts IsNot Nothing AndAlso seatParts.Length = 3 Then
            Dim values(2) As Integer
            If Enumerable.Range(0, 3).All(Function(i) Integer.TryParse(seatParts(i), Globalization.NumberStyles.AllowLeadingSign, invariant, values(i)) AndAlso Math.Abs(values(i)) <= SeatLimitMm) Then
                changed = changed OrElse SeatRightMm <> values(0) OrElse SeatUpMm <> values(1) OrElse SeatForwardMm <> values(2)
                SeatRightMm = values(0) : SeatUpMm = values(1) : SeatForwardMm = values(2)
            End If
        End If
        Dim hudParts = ReadMenuFile(Path.Combine(context.UserRoot, "hud.txt"))
        If hudParts IsNot Nothing AndAlso hudParts.Length = 5 Then
            Dim follow, size, right, up As Integer
            Dim distance As Double
            If Integer.TryParse(hudParts(0), Globalization.NumberStyles.None, invariant, follow) AndAlso (follow = 0 OrElse follow = 1) AndAlso
               Double.TryParse(hudParts(1), Globalization.NumberStyles.AllowDecimalPoint, invariant, distance) AndAlso
               Integer.TryParse(hudParts(2), Globalization.NumberStyles.None, invariant, size) AndAlso
               Integer.TryParse(hudParts(3), Globalization.NumberStyles.AllowLeadingSign, invariant, right) AndAlso
               Integer.TryParse(hudParts(4), Globalization.NumberStyles.AllowLeadingSign, invariant, up) Then
                Dim centimetres = CInt(Math.Round(distance * 100))
                If centimetres >= 15 AndAlso centimetres <= 2000 AndAlso size >= 10 AndAlso size <= 200 AndAlso right >= -100 AndAlso right <= 100 AndAlso up >= -100 AndAlso up <= 60 Then
                    changed = changed OrElse HudFollow <> (follow = 1) OrElse HudDistanceCm <> centimetres OrElse HudSize <> size OrElse HudRight <> right OrElse HudUp <> up
                    HudFollow = follow = 1 : HudDistanceCm = centimetres : HudSize = size : HudRight = right : HudUp = up
                End If
            End If
        End If
        Return changed
    End Function

    ' A menu file's space-separated values, then the file is deleted; Nothing when it is absent or unreadable.
    Private Shared Function ReadMenuFile(path As String) As String()
        Try
            If Not File.Exists(path) Then Return Nothing
            SafeFiles.NoLinks(path)
            If New FileInfo(path).Length > 256 Then File.Delete(path) : Return Nothing
            Dim text = File.ReadAllText(path).Trim()
            File.Delete(path)
            Return text.Split(" "c, StringSplitOptions.RemoveEmptyEntries)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            Return Nothing
        End Try
    End Function
    ' F1 2020's window during a VR session on the flat virtual screen (windowed, journaled and restored afterwards;
    ' ProJict 4fc4a27b).
    Public Shared ReadOnly VrWindowSizes As (Width As Integer, Height As Integer)() = {(1280, 720), (1600, 900), (1920, 1080), (2560, 1440)}
    Public Property VrWindowWidth As Integer = 1920
    Public Property VrWindowHeight As Integer = 1080
    Public Property RecenterKey As Integer = RecenterShortcut.DefaultKey
    Public Property RecenterModifiers As Integer = 0
    ' True: recentering turns to face forward and keeps the horizon level (as in GRID2VR and DIRT3VR).
    Public Property RecenterKeepLevel As Boolean = True
    ' Controls: a controller, wheel or button-box button that also recenters (launcher/RecenterDevice.vb, from DIRT3VR);
    ' machine-specific, Nothing for none.
    Public Property RecenterDevice As RecenterDeviceBinding
    ' DirectInput devices the launcher has seen (instance GUID, as driving_input.dll writes it, to the device's name), so
    ' the Controls tab can name the wheel of a seat menu button in wheel.txt. Only labels depend on it.
    Public Const MaxControllerNames As Integer = 32
    Public Property ControllerNames As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)
    ' Controls > Controllers: Launch and Launch VR name bound controllers that are not connected (ControllerCheck.vb).
    ' The question's Don't ask again turns it off; the Controls tab turns it back on.
    Public Property WarnMissingControllers As Boolean = True

    ' Remembers device names for the labels, the newest kept when there are too many.
    Public Sub RememberControllers(seen As IEnumerable(Of KeyValuePair(Of String, String)))
        ' Rebuilt in order (a Dictionary reuses removed slots, so removing and adding would not keep it).
        Dim order As New List(Of KeyValuePair(Of String, String))(If(ControllerNames, New Dictionary(Of String, String)()))
        For Each item In seen.ToArray()
            If Not ControllerName(item.Key, item.Value) Then Continue For
            order.RemoveAll(Function(entry) String.Equals(entry.Key, item.Key, StringComparison.OrdinalIgnoreCase))
            order.Add(item)
        Next
        ControllerNames = New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)
        For Each item In order.Skip(Math.Max(0, order.Count - MaxControllerNames))
            ControllerNames(item.Key) = item.Value
        Next
    End Sub

    Private Shared Function ControllerName(id As String, name As String) As Boolean
        Dim parsed As Guid
        Return id IsNot Nothing AndAlso id.Length = 38 AndAlso Guid.TryParseExact(id, "B", parsed) AndAlso
            Not String.IsNullOrWhiteSpace(name) AndAlso name.Length <= 260 AndAlso Not name.Any(Function(c) Char.IsControl(c))
    End Function
    ' Toggle VR between stereo and the flat virtual screen, 0 = no key. F12: F1 2020 binds F1 to F11 itself (its
    ' actionmaps\keyboard.xml; F6, DIRT3VR's key, switches the main menu's tabs), and leaves F12 free.
    Public Const DefaultToggleVrKey As Integer = 123
    ' The default before the key did anything (no UI or renderer used it): F6 alone, moved to F12 by Load.
    Public Const OldDefaultToggleVrKey As Integer = 117
    Public Property ToggleVrKey As Integer = DefaultToggleVrKey
    Public Property ToggleVrModifiers As Integer
    ' Controls: a controller, wheel or button-box button that also toggles VR (DIRT3VR's ToggleVrDevice); machine-specific,
    ' Nothing for none. Watched like the recenter button (SessionControls.vb), never the same button.
    Public Property ToggleVrDevice As RecenterDeviceBinding
    ' "normal" (F1 2020's menus), "practice" or "race": the direct start (DirectStart.vb), with Launch and Launch VR.
    Public Property LaunchMode As String = "normal"
    Public Property DirectTrack As String = "melbourne"
    Public Property DirectWeather As String = "clear"
    Public Property DirectDriver As String = "sebastian_vettel"
    Public Property DirectLaps As Integer = 3
    Public Property DirectOpponents As Integer = 19
    Public Property DirectGridSlot As Integer = 10
    Public Property DirectCamera As String = "cockpit"
    ' After the finish: F1 2020 quits (False), or starts the same session again (True).
    Public Property DirectRepeat As Boolean
    ' Launcher > Difficulty and assists for the direct start (DirectAssists.vb): -1 and "game" keep F1 2020's own.
    Public Property DirectAiLevel As Integer = -1
    Public Property DirectGearbox As String = "game"
    Public Property DirectBrakingAssist As String = "game"
    Public Property DirectAbs As String = "game"
    Public Property DirectTractionControl As String = "game"
    Public Property DirectRacingLine As String = "game"
    Public Property DirectDamage As String = "game"
    Public Property DirectFlashbacks As String = "game"
    ' Graphics > Performance (3D sessions, off by default: each trades looks for frame rate).
    ' The game's own cheaper modes for the car's reflection cube, its environment map and the mirrors (journaled).
    Public Property LighterReflections As Boolean
    ' Mirrors and reflections rendered on one game frame of each stereo pair only (experimental; shadows always render).
    Public Property SharedOncePerPair As Boolean
    ' Frame generation 2x (experimental, docs/research/frame-generation.md): 3D renders at half the headset's rate and a
    ' frame made from the last pair's eyes and depth fills each gap.
    Public Property FrameGeneration As Boolean
    ' Anti-aliasing in 3D (ProJict 56032356 and 7f002fdd, docs/research/each-eye.md, foveated-rendering.md): CMAA2, F1
    ' 2020's own edge smoothing within each frame ("cmaa2", the default); DLSS ("dlss"), which takes the previous frame,
    ' the other eye's in 3D, and works once both eyes render the same horizontal field of view (matched eyes,
    ' MatchesEyes: the scene is made wider to keep the eyes' sharpness, EyeFov); or none ("off"). The game's TAA with
    ' matched eyes flickers and smears in motion (docs/research/foveated-rendering.md, 2026-12-20) and stays a lab
    ' switch (F12020VR_RESEARCH_TAA_EYES=matched); checkerboard rendering and FidelityFX sharpening stay off.
    Public Shared ReadOnly VrAntiAliasingModes As String() = {"cmaa2", "dlss", "off"}
    Public Shared Function MatchesEyes(mode As String) As Boolean
        Return mode = "taa" OrElse mode = "dlss"
    End Function
    Public Property VrAntiAliasing As String = "cmaa2"
    ' DLSS's mode and sharpening in 3D (src/dlss_settings.h): F1 2020 has DLSS Quality only, without sharpening; the
    ' session patches its quality value and sharpening. Sharpness 0 is off, 10-100 % DLSS's own sharpening.
    Public Shared ReadOnly VrDlssModes As String() = {"quality", "balanced", "performance", "ultra_performance"}
    Public Property VrDlssMode As String = "quality"
    Public Property VrDlssSharpness As Integer
    ' Graphics > Quality: F1 2020's own options for VR sessions (GraphicsQuality.vb), field -> choice id; an absent option
    ' keeps the game's own setting.
    Public Property VrGraphicsQuality As New Dictionary(Of String, String)
    ' Graphics > Desktop (DesktopGraphics.vb): a normal Launch's display, anti-aliasing and quality; "game" (or an absent
    ' quality option) keeps the game's own setting.
    Public Property DesktopDisplayMode As String = "game"
    Public Property DesktopResolution As String = "game"
    Public Property DesktopVSync As String = "game"
    Public Property DesktopAntiAliasing As String = "game"
    Public Property DesktopGraphicsQuality As New Dictionary(Of String, String)
    ' VR sessions skip the intro logos and the transition videos (src/video_playback.h); the menus' own videos stay.
    Public Property SkipIntroVideos As Boolean = True
    ' VR field of view and helmet view, as in DIRT3VR (#16a86c75, #47d16d40).
    Public Const MinimumVrFieldOfView As Integer = 70
    Public Const MinimumHelmetFieldOfView As Integer = 50
    Public Property VrFieldOfView As Integer = 100
    Public Property VrHelmetView As Boolean

    Public Shared Function MinimumFieldOfView(helmetView As Boolean) As Integer
        Return If(helmetView, MinimumHelmetFieldOfView, MinimumVrFieldOfView)
    End Function

    Public Function VrFovWidth() As Integer
        Return If(VrHelmetView, 100, VrFieldOfView)
    End Function

    Public Function VrFovHeight() As Integer
        Return VrFieldOfView
    End Function

    ' Why a key can't toggle VR, or "" when it can (0 = no key): never the recenter key.
    Public Shared Function ToggleVrKeyProblem(key As Integer, modifiers As Integer, recenterKey As Integer, recenterModifiers As Integer) As String
        If key = 0 Then Return ""
        If Not RecenterShortcut.Valid(key, modifiers) Then Return "Choose another Toggle VR key. Windows shortcuts such as Alt+Tab are reserved."
        If key = recenterKey AndAlso modifiers = recenterModifiers Then Return "Toggle VR and recentering need different keys."
        Return ""
    End Function

    Public Sub Validate()
        If Version <> 1 Then Throw New IOException("Unsupported launcher settings version. The existing settings were preserved.")
        If Not VrRuntime.Modes.Contains(RuntimeMode) Then Throw New IOException("Choose VDXR, SteamVR or another OpenXR runtime.")
        If OtherRuntimeManifest Is Nothing OrElse OtherRuntimeManifest.Length > 32768 Then Throw New IOException("Invalid OpenXR runtime path.")
        If SteamRuntimeManifest Is Nothing OrElse SteamRuntimeManifest.Length > 32768 Then Throw New IOException("Invalid SteamVR runtime path.")
        If VdxrRuntimeManifest Is Nothing OrElse VdxrRuntimeManifest.Length > 32768 Then Throw New IOException("Invalid VDXR runtime path.")
        If VrRenderScale < 50 OrElse VrRenderScale > 300 Then Throw New IOException("Choose a VR render scale between 50% and 300%.")
        If Not VrWindowSizes.Contains((VrWindowWidth, VrWindowHeight)) Then Throw New IOException("Choose one of the listed game window sizes for VR.")
        If Not VrAntiAliasingModes.Contains(VrAntiAliasing) Then Throw New IOException("Choose CMAA2, DLSS or Off for anti-aliasing in 3D.")
        If Not VrDlssModes.Contains(VrDlssMode) Then Throw New IOException("Choose Quality, Balanced, Performance or Ultra Performance for DLSS.")
        If VrDlssSharpness < 0 OrElse VrDlssSharpness > 100 OrElse VrDlssSharpness Mod 10 <> 0 Then Throw New IOException("Choose DLSS sharpening from Off to 100 % in steps of 10 %.")
        If Not CockpitWheels.Contains(CockpitWheel) Then Throw New IOException("Choose Default or Follow for the cockpit steering wheel.")
        If WheelRotation < MinWheelRotation OrElse WheelRotation > MaxWheelRotation Then
            Throw New IOException("Choose a wheel rotation from " & MinWheelRotation & "° to " & MaxWheelRotation & "°.")
        End If
        If RumbleStrength < 100 OrElse RumbleStrength > 400 OrElse RumbleStrength Mod 10 <> 0 Then RumbleStrength = DefaultRumbleStrength
        If Not PerformanceDisplays.Contains(PerformanceDisplay) Then PerformanceDisplay = "off"
        If VrScreenDistanceCm < MinScreenDistanceCm OrElse VrScreenDistanceCm > MaxScreenDistanceCm OrElse VrScreenDistanceCm Mod 50 <> 0 Then VrScreenDistanceCm = 300
        If VrScreenSize < MinScreenSize OrElse VrScreenSize > MaxScreenSize OrElse VrScreenSize Mod 10 <> 0 Then VrScreenSize = 100
        If RumbleEngine < 0 OrElse RumbleEngine > 100 OrElse RumbleEngine Mod 5 <> 0 Then RumbleEngine = DefaultRumbleEngine
        If RumbleBraking < 0 OrElse RumbleBraking > 100 OrElse RumbleBraking Mod 5 <> 0 Then RumbleBraking = DefaultRumbleBraking
        If HudDistanceCm < 15 OrElse HudDistanceCm > 2000 OrElse HudSize < 10 OrElse HudSize > 200 OrElse HudRight < -100 OrElse HudRight > 100 OrElse HudUp < -100 OrElse HudUp > 60 Then
            Throw New IOException("Choose a HUD distance of 0.15-20 m, a size of 10-200 %, sideways -100 to 100 cm and height -100 to 60 cm.")
        End If
        If Math.Abs(SeatRightMm) > SeatLimitMm OrElse Math.Abs(SeatUpMm) > SeatLimitMm OrElse Math.Abs(SeatForwardMm) > SeatLimitMm Then
            Throw New IOException("Choose seat offsets within 50 cm.")
        End If
        If Not RecenterShortcut.Valid(RecenterKey, RecenterModifiers) Then Throw New IOException("Choose another recenter key. Windows shortcuts such as Alt+Tab are reserved.")
        RecenterDevice?.Validate()
        If ToggleVrDevice IsNot Nothing Then
            ToggleVrDevice.Validate("Toggle VR")
            If ToggleVrDevice.SameInput(RecenterDevice) Then Throw New IOException("Toggle VR and recentering need different controller buttons.")
        End If
        ' Cosmetic: unusable names are dropped rather than refused.
        Dim names = If(ControllerNames, New Dictionary(Of String, String)()).ToArray()
        ControllerNames = Nothing
        RememberControllers(names)
        Dim toggleKey = ToggleVrKeyProblem(ToggleVrKey, ToggleVrModifiers, RecenterKey, RecenterModifiers)
        If toggleKey <> "" Then Throw New IOException(toggleKey)
        If ToggleVrKey = 0 Then ToggleVrModifiers = 0
        DirectStart.Validate(Me)
        DirectAssists.Validate(Me)
        DesktopGraphics.Validate(Me)
        VrGraphicsQuality = GraphicsCatalog.Current.Normalize(If(VrGraphicsQuality, New Dictionary(Of String, String)))
        If VrFieldOfView < MinimumFieldOfView(VrHelmetView) OrElse VrFieldOfView > 100 Then
            Throw New IOException(If(VrHelmetView, "Choose a VR field of view from " & MinimumHelmetFieldOfView & "% to 100% for Helmet view.",
                                     "Choose a VR field of view from " & MinimumVrFieldOfView & "% to 100%, or tick Helmet view to go down to " & MinimumHelmetFieldOfView & "%."))
        End If
    End Sub

    Public Shared Function Load(context As InstallContext) As LauncherSettings
        If Not File.Exists(context.PreferencesPath) Then Return New LauncherSettings With {.SteamRuntimeManifest = Discovery.SteamRuntime(), .VdxrRuntimeManifest = Discovery.VdxrRuntime()}
        Dim value = SafeFiles.ReadJson(Of LauncherSettings)(context.PreferencesPath)
        If value.ToggleVrKey = OldDefaultToggleVrKey AndAlso value.ToggleVrModifiers = 0 Then value.ToggleVrKey = DefaultToggleVrKey
        If value.RecenterKey = RecenterShortcut.OldDefaultKey AndAlso value.RecenterModifiers = 0 AndAlso
            Not (value.ToggleVrKey = RecenterShortcut.DefaultKey AndAlso value.ToggleVrModifiers = 0) Then value.RecenterKey = RecenterShortcut.DefaultKey
        value.Validate()
        If String.IsNullOrWhiteSpace(value.VdxrRuntimeManifest) Then value.VdxrRuntimeManifest = Discovery.VdxrRuntime()
        Return value
    End Function

    Public Sub Save(context As InstallContext)
        Validate() : SafeFiles.SaveJson(context.PreferencesPath, Me)
    End Sub
End Class

Public Module Discovery
    Public Const SteamFolderName As String = "F1 2020"

    Public Function VdxrRuntime() As String
        Return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "Virtual Desktop Streamer", "OpenXR", "virtualdesktop-openxr.json")
    End Function

    Public Function SteamLibraries() As IEnumerable(Of String)
        Dim roots As New List(Of String)
        Try
            Using key = Registry.CurrentUser.OpenSubKey("Software\Valve\Steam")
                Dim path = TryCast(key?.GetValue("SteamPath"), String)
                If Not String.IsNullOrWhiteSpace(path) Then roots.Add(path.Replace("/", "\"))
            End Using
        Catch ex As Exception When TypeOf ex Is Security.SecurityException OrElse TypeOf ex Is UnauthorizedAccessException
            ' Discovery is optional; default install and manual selection remain available.
        End Try
        roots.Add(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Steam"))
        For Each root In roots.ToArray()
            Dim libraries = Path.Combine(root, "steamapps", "libraryfolders.vdf")
            Try
                If File.Exists(libraries) Then
                    For Each match As Match In Regex.Matches(File.ReadAllText(libraries), """path""\s+""([^""]+)""")
                        roots.Add(match.Groups(1).Value.Replace("\\", "\"))
                    Next
                End If
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                ' A protected library listing must not prevent selecting a game manually.
            End Try
        Next
        Return roots.Distinct(StringComparer.OrdinalIgnoreCase)
    End Function

    ' Setup installs the launcher in an F12020VR subfolder of the game; a portable
    ' copy may also sit in the game folder itself.
    Public Function GameFolderNear(folder As String) As String
        Dim own = Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder))
        For Each candidate In {own, Path.GetDirectoryName(own)}
            If candidate IsNot Nothing AndAlso File.Exists(Path.Combine(candidate, InstallContext.ExecutableName)) Then Return candidate
        Next
        Return Nothing
    End Function

    ' Settings > Paths and runtime > Choose game folder…: the player's choice, used at every later start while it still
    ' has F1 2020 (one file beside the game folders' data folders; the tests point it elsewhere).
    Public Property ChoiceFile As String = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "F12020VR", "game-folder.txt")

    Public Function ChosenGameFolder() As String
        Try
            If Not File.Exists(ChoiceFile) Then Return Nothing
            Dim folder = File.ReadAllText(ChoiceFile).Trim()
            If folder = "" OrElse Not Path.IsPathFullyQualified(folder) OrElse Not File.Exists(Path.Combine(folder, InstallContext.Dx12ExecutableName)) Then Return Nothing
            Return Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder))
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is ArgumentException OrElse TypeOf ex Is NotSupportedException
            Return Nothing
        End Try
    End Function

    Public Sub ChooseGameFolder(folder As String)
        SafeFiles.WriteAtomic(ChoiceFile, Encoding.UTF8.GetBytes(Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder))))
    End Sub

    ' The chosen folder, the one Setup installed the launcher in, then Steam's libraries.
    Public Function GamePath() As String
        Dim chosen = ChosenGameFolder()
        If chosen IsNot Nothing Then Return chosen
        Dim near = GameFolderNear(AppContext.BaseDirectory)
        If near IsNot Nothing Then Return near
        For Each root In SteamLibraries()
            Dim candidate = Path.Combine(root, "steamapps", "common", SteamFolderName)
            If File.Exists(Path.Combine(candidate, InstallContext.ExecutableName)) Then Return candidate
        Next
        Return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Steam", "steamapps", "common", SteamFolderName)
    End Function

    Public Function SteamRuntime() As String
        For Each root In SteamLibraries()
            Dim candidate = Path.Combine(root, "steamapps", "common", "SteamVR", "steamxr_win64.json")
            If File.Exists(candidate) Then Return candidate
        Next
        Return ""
    End Function
End Module
