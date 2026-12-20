Imports System.Windows.Forms

' Adapted from DIRT3VR launcher/Program.vb (0bb2fdf), with DiRT2VR's session process and file worker
' (launcher/Program.vb, 05d3cf9):
'   F12020VR.exe                         the launcher window
'   F12020VR.exe --launch                one VR session (started by the window with --confirm-addons: it asks before turning off an OpenXR add-on that stops VR; also usable from a shell, add --quiet)
'   F12020VR.exe --restore               restore files an interrupted session left
'   F12020VR.exe --worker <operation>    the game folder's proxy, retried elevated when access is denied
'   --discover, --check-install, --check-uninstall, --probe-runtime   for Setup and diagnostics
'   F12020VR.exe --cleanup-plan <file> | --cleanup-run <file> | --cleanup-uninstall   Clean up (Cleanup.vb) from a shell or the uninstaller
' Lab options of --launch: --stop-after <seconds>, --diagnostics, --window 1280x720, --runtime-manifest <json>
' (xr-sim, for one), --research, --research-env NAME=VALUE (F12020VR_RESEARCH_* only, for the DX12 proxy too; development builds carry
' the research proxy), --benchmark <camera> [--track melbourne --weather clear --cars 20 --laps 1] to drive straight
' into a race through F1 2020's benchmark mode (its file in <game>\benchmark is journaled like the others), --background
' (the game hands the foreground back), --lab-capture (the headset's screen image saved as BMPs in the log folder),
' --stereo / --flat (3D or the virtual screen whatever the saved setting), --lab-dx12, --graphics
' element|attribute|value, --steady-camera on|off, --fsr on|off (Graphics > VR rendering > Upscaling for this session), --antialiasing cmaa2|dlss|off (Graphics > Anti-aliasing in 3D for this session), --dlss-mode quality|balanced|performance|ultra_performance --dlss-sharpness <0-100> (its DLSS mode and sharpening),
' --lab-recenter-at <seconds> (a recenter request as a bound
' controller button would make), --lab-toggle-vr-at <seconds> (the same for Toggle VR), --driving-controls <json> (Controls > Driving's file for this session),
' --cockpit-wheel game|follow --wheel-rotation <180-2520> (Controls > Driving > Cockpit steering wheel for this session),
' --performance-display off|follow|fixed (Settings > Diagnostics > FPS, GPU + CPU usage for this session), --vr-screen
' <distance>,<size> (Graphics > VR screen for this session: 1.5-6 m, 50-200 %), --lab-stop-vr-at
' <seconds> (Stop VR as the launcher's button makes it, that long after the game started) and
' --assists ai=85,gearbox=automatic,braking=off,abs=on,tc=off,line=corners,damage=full,flashbacks=off (Launcher >
' Difficulty and assists for this session, any of them).
' The saved settings stay as they are.
Public Module Program
    ' The launcher window closes or keeps running in the tray as before; only the session and worker modes exit with these.
    Public Const CancelledLaunchExitCode As Integer = 1223

    <STAThread>
    Public Function Main(arguments As String()) As Integer
        Dim quiet = arguments.Contains("--quiet") OrElse arguments.Contains("--worker")
        Try
            If arguments.Contains("--discover") Then
                ' Setup asks for the detected game folder before choosing its destination.
                SafeFiles.WriteAtomic(Argument(arguments, "--discover", Nothing), Text.Encoding.UTF8.GetBytes(Path.TrimEndingDirectorySeparator(Discovery.GamePath())))
                Return 0
            End If
            Dim context As New InstallContext(Argument(arguments, "--game", Discovery.GamePath()), If(arguments.Contains("--worker"), Argument(arguments, "--owner-base", Nothing), Nothing))
            If arguments.Contains("--worker") Then Return RunWorker(context, arguments)
            If arguments.Contains("--check-install") Then
                ' Setup must not replace the launcher mid-session or while files wait to be restored.
                context.ValidateGame() : context.RequireClosed()
                If VrSession.Running() Then Throw New IOException("An F12020VR session is running. Let it finish first.")
                If New SessionFiles(context).Pending Then Throw New IOException("F12020VR still has files to restore from an earlier session. Open F12020VR and choose Restore original files, then install again.")
                Console.WriteLine("Supported F1 2020 executable (Steam build 6711724).")
                Return 0
            End If
            If arguments.Contains("--check-uninstall") Then
                ' Uninstalling first restores whatever an interrupted session left.
                context.RequireClosed()
                If New SessionFiles(context).Pending OrElse SteamVrTheater.Pending(context) Then VrSession.Exclusive(Sub() VrSession.Restore(context))
                Return 0
            End If
            If arguments.Contains("--cleanup-plan") OrElse arguments.Contains("--cleanup-run") Then
                ' Clean up from a shell (support, tests), as DiRT1VR's: --cleanup-plan <file> writes what Settings >
                ' Diagnostics > Clean up would list, --cleanup-run <file> moves the entries it ticks to the Recycle Bin and
                ' writes what it did. Exit code 3 when something was left in place.
                Dim moving = arguments.Contains("--cleanup-run")
                Dim report = Path.GetFullPath(Argument(arguments, If(moving, "--cleanup-run", "--cleanup-plan"), Nothing))
                Dim plan = Cleanup.Plan(context)
                Dim result = If(moving, Cleanup.Run(context, plan.Items.Where(Function(item) item.Ticked)), Nothing)
                SafeFiles.WriteAtomic(report, Text.Encoding.UTF8.GetBytes(String.Join(vbCrLf, Cleanup.Report(plan, result)) & vbCrLf))
                Return If(result Is Nothing OrElse result.Problems.Count = 0, 0, 3)
            End If
            If arguments.Contains("--cleanup-uninstall") Then
                ' The uninstaller's, when the player chose it: every session log and update download of this game folder.
                ' Settings, profiles, driving controls and recovery records stay, for a reinstall.
                Dim plan = Cleanup.Plan(context, everything:=True)
                Dim chosen = plan.Items.Where(Function(item) item.Ticked AndAlso (item.Kind = CleanupKind.Installer OrElse item.Kind = CleanupKind.Download OrElse item.Kind = CleanupKind.SessionLogs))
                Return If(Cleanup.Run(context, chosen, everything:=True).Problems.Count = 0, 0, 3)
            End If
            If arguments.Contains("--restore") Then
                context.RequireClosed()
                Dim theater = ""
                VrSession.Exclusive(Sub() theater = VrSession.Restore(context))
                Console.WriteLine("Original files restored." & If(theater = "", "", " " & theater))
                Return 0
            End If
            If arguments.Contains("--probe-runtime") Then
                Dim settings = LauncherSettings.Load(context)
                settings.RuntimeMode = Argument(arguments, "--runtime", settings.RuntimeMode)
                settings.Validate()
                If settings.RuntimeMode = "steamvr" Then
                    settings.SteamRuntimeManifest = Argument(arguments, "--manifest", settings.SteamRuntimeManifest)
                ElseIf settings.RuntimeMode = "other" Then
                    settings.OtherRuntimeManifest = Argument(arguments, "--manifest", settings.OtherRuntimeManifest)
                Else
                    settings.VdxrRuntimeManifest = Argument(arguments, "--manifest", settings.VdxrRuntimeManifest)
                End If
                Console.WriteLine(VrRuntime.ProbeAsync(context, settings).GetAwaiter().GetResult())
                Return 0
            End If
            If arguments.Contains("--launch") Then
                Call (New VrSession(context, SessionOptions(arguments))).Run()
                Return 0
            End If
            Application.SetCompatibleTextRenderingDefault(False)
            Application.SetHighDpiMode(HighDpiMode.PerMonitorV2)
            Application.SetColorMode(SystemColorMode.System)
            Application.EnableVisualStyles()
            ' One launcher per Windows sign-in: starting it again shows the running window.
            Using instance As New SingleInstance("F12020VR")
                If Not instance.Primary Then
                    instance.SignalPrimary()
                    Return 0
                End If
                Return RunLauncher(context, instance)
            End Using
        Catch ex As Exception
            Dim errorLog = Array.IndexOf(arguments, "--error-log")
            If errorLog >= 0 AndAlso errorLog + 1 < arguments.Length Then
                Try
                    SafeFiles.WriteAtomic(arguments(errorLog + 1), Text.Encoding.UTF8.GetBytes(ex.Message))
                Catch
                    ' The nonzero exit code still reports the failure to Setup.
                End Try
            End If
            If quiet OrElse arguments.Any(Function(a) a.StartsWith("--check", StringComparison.Ordinal) OrElse a.StartsWith("--cleanup", StringComparison.Ordinal) OrElse a = "--probe-runtime" OrElse a = "--discover") Then
                Console.Error.WriteLine(ex.Message)
            Else
                MessageBox.Show(ex.Message, "F12020VR", MessageBoxButtons.OK, MessageBoxIcon.Error)
            End If
            Return 1
        End Try
    End Function

    Private Function RunWorker(context As InstallContext, arguments As String()) As Integer
        Dim operation = Argument(arguments, "--worker", "")
        Try
            Worker.Run(context, operation, Argument(arguments, "--payload", ""), Argument(arguments, "--expect", ""), Argument(arguments, "--proxy-name", SessionFiles.Dx12Proxy))
            Return 0
        Catch ex As Exception
            Dim failure = WorkerFailure.FromException(operation, arguments.Contains("--worker-elevated"), ex)
            Dim token = Argument(arguments, "--worker-result", "")
            If token <> "" Then
                Try
                    Dim path = WorkerFailure.ResultPath(context, token)
                    SafeFiles.NoLinks(path)
                    SafeFiles.SaveJson(path, failure)
                Catch
                    ' The launcher still reports the exit code.
                End Try
            End If
            Return failure.ExitCode
        End Try
    End Function

    Private Function SessionOptions(arguments As String()) As VrSessionOptions
        Dim result As New VrSessionOptions With {.Research = arguments.Contains("--research"), .Diagnostics = arguments.Contains("--diagnostics"), .Stereo = If(arguments.Contains("--stereo"), True, If(arguments.Contains("--flat"), False, CType(Nothing, Boolean?))), .LabDx12 = arguments.Contains("--lab-dx12"),
                                                 .Background = arguments.Contains("--background"), .LabCapture = arguments.Contains("--lab-capture"),
                                                 .NoBackgroundPlay = arguments.Contains("--no-background-play"), .ConfirmAddOns = arguments.Contains("--confirm-addons"), .Desktop = arguments.Contains("--desktop"),
                                                 .LighterReflections = arguments.Contains("--lighter-reflections"), .SharedOncePerPair = arguments.Contains("--shared-once-per-pair"),
                                                 .NoSharedOncePerPair = arguments.Contains("--no-shared-once-per-pair")}
        Dim scale = Argument(arguments, "--render-scale", "")
        If scale <> "" Then
            Dim percent As Integer
            If Not Integer.TryParse(scale, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, percent) OrElse percent < 50 OrElse percent > 150 Then Throw New ArgumentException("--render-scale takes 50 to 150 (percent).")
            result.RenderScale = percent
        End If
        result.HelmetView = arguments.Contains("--helmet-view")
        Dim steady = Argument(arguments, "--steady-camera", "")
        If steady <> "" Then
            If steady <> "on" AndAlso steady <> "off" Then Throw New ArgumentException("--steady-camera takes on or off.")
            result.SteadyCamera = steady = "on"
        End If
        result.FrameGeneration = Argument(arguments, "--frame-generation", "")
        If result.FrameGeneration <> "" AndAlso result.FrameGeneration <> "off" AndAlso result.FrameGeneration <> "2x" Then Throw New ArgumentException("--frame-generation takes off or 2x.")
        result.AntiAliasing = Argument(arguments, "--antialiasing", "")
        If result.AntiAliasing <> "" AndAlso Not LauncherSettings.VrAntiAliasingModes.Contains(result.AntiAliasing) Then Throw New ArgumentException("--antialiasing takes " & String.Join(", ", LauncherSettings.VrAntiAliasingModes) & ".")
        result.DlssMode = Argument(arguments, "--dlss-mode", "")
        If result.DlssMode <> "" AndAlso Not LauncherSettings.VrDlssModes.Contains(result.DlssMode) Then Throw New ArgumentException("--dlss-mode takes " & String.Join(", ", LauncherSettings.VrDlssModes) & ".")
        Dim sharpness = Argument(arguments, "--dlss-sharpness", "")
        If sharpness <> "" Then
            Dim parsed As Integer
            If Not Integer.TryParse(sharpness, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, parsed) OrElse parsed > 100 OrElse parsed Mod 10 <> 0 Then Throw New ArgumentException("--dlss-sharpness takes 0 to 100 in steps of 10.")
            result.DlssSharpness = parsed
        End If
        Dim fsr = Argument(arguments, "--fsr", "")
        If fsr <> "" Then
            If fsr <> "on" AndAlso fsr <> "off" Then Throw New ArgumentException("--fsr takes on or off.")
            result.Upscale = fsr = "on"
        End If
        Dim screenArgument = Argument(arguments, "--vr-screen", "")
        If screenArgument <> "" Then
            Dim parts = screenArgument.Split(","c)
            Dim distance As Decimal, size As Integer
            If parts.Length <> 2 OrElse Not Decimal.TryParse(parts(0), Globalization.NumberStyles.AllowDecimalPoint, Globalization.CultureInfo.InvariantCulture, distance) OrElse
               Not Integer.TryParse(parts(1), Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, size) OrElse
               distance * 100D Mod 50D <> 0D OrElse distance * 100D < LauncherSettings.MinScreenDistanceCm OrElse distance * 100D > LauncherSettings.MaxScreenDistanceCm OrElse
               size Mod 10 <> 0 OrElse size < LauncherSettings.MinScreenSize OrElse size > LauncherSettings.MaxScreenSize Then
                Throw New ArgumentException("--vr-screen takes <distance 1.5-6 m in 0.5 m steps>,<size 50-200 % in 10 % steps>, e.g. 4.5,120.")
            End If
            result.ScreenDistanceCm = CInt(distance * 100D) : result.ScreenSize = size
        End If
        result.PerformanceDisplay = Argument(arguments, "--performance-display", "")
        If result.PerformanceDisplay <> "" AndAlso Not LauncherSettings.PerformanceDisplays.Contains(result.PerformanceDisplay) Then Throw New ArgumentException("--performance-display takes off, follow or fixed.")
        result.CockpitWheel = Argument(arguments, "--cockpit-wheel", "")
        If result.CockpitWheel <> "" AndAlso Not LauncherSettings.CockpitWheels.Contains(result.CockpitWheel) Then Throw New ArgumentException("--cockpit-wheel takes game or follow.")
        Dim rotation = Argument(arguments, "--wheel-rotation", "")
        If rotation <> "" Then
            Dim degrees As Integer
            If Not Integer.TryParse(rotation, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, degrees) OrElse
               degrees < LauncherSettings.MinWheelRotation OrElse degrees > LauncherSettings.MaxWheelRotation Then
                Throw New ArgumentException("--wheel-rotation takes " & LauncherSettings.MinWheelRotation & " to " & LauncherSettings.MaxWheelRotation & " (degrees lock to lock).")
            End If
            result.WheelRotation = degrees
        End If
        Dim flat = Argument(arguments, "--flat-views", "")
        If flat <> "" Then
            If flat <> "none" AndAlso flat.Split(","c).Any(Function(part) part <> "car" AndAlso part <> "cinematic") Then Throw New ArgumentException("--flat-views takes none or car,cinematic (either or both).")
            result.FlatViews = If(flat = "none", "", flat)
        End If
        result.LaunchMode = Argument(arguments, "--launch-mode", "")
        If result.LaunchMode <> "" AndAlso Not DirectStart.Modes.Contains(result.LaunchMode) Then Throw New ArgumentException("--launch-mode takes normal, practice or race.")
        ' Lab: with --launch-mode and no --benchmark, --track and --weather pick the direct start's track and weather for this
        ' session only (a still car on the grid in clear weather: shimmer, docs/research/foveated-rendering.md).
        If result.LaunchMode <> "" AndAlso Argument(arguments, "--benchmark", "") = "" Then
            result.DirectTrack = Argument(arguments, "--track", "")
            If result.DirectTrack <> "" AndAlso Not DirectStart.Tracks.Any(Function(t) t.Id = result.DirectTrack) Then Throw New ArgumentException("--track takes one of " & String.Join(", ", DirectStart.Tracks.Select(Function(t) t.Id)) & ".")
            result.DirectWeather = Argument(arguments, "--weather", "")
            If result.DirectWeather <> "" AndAlso Not DirectStart.Weathers.Any(Function(w) w.Id = result.DirectWeather) Then Throw New ArgumentException("--weather takes one of " & String.Join(", ", DirectStart.Weathers.Select(Function(w) w.Id)) & ".")
        End If
        result.Assists = Argument(arguments, "--assists", "")
        If result.Assists <> "" Then DirectAssists.Apply(New LauncherSettings(), result.Assists)
        result.QualityPreset = Argument(arguments, "--quality", "")
        If result.QualityPreset <> "" AndAlso result.QualityPreset <> "game" AndAlso GraphicsCatalog.Current.PresetById(result.QualityPreset) Is Nothing Then
            Throw New ArgumentException("--quality takes game or " & String.Join(", ", GraphicsCatalog.Current.Presets.Select(Function(p) p.Id)) & ".")
        End If
        Dim fov = Argument(arguments, "--fov", "")
        If fov <> "" Then
            Dim percent As Integer
            Dim lowest = LauncherSettings.MinimumFieldOfView(result.HelmetView)
            If Not Integer.TryParse(fov, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, percent) OrElse percent < lowest OrElse percent > 100 Then
                Throw New ArgumentException("--fov takes " & lowest & " to 100 (percent; down to " & LauncherSettings.MinimumHelmetFieldOfView & " with --helmet-view).")
            End If
            result.FieldOfView = percent
        End If
        Dim stopVrAt = Argument(arguments, "--lab-stop-vr-at", "")
        If stopVrAt <> "" Then
            Dim value As Integer
            If Not Integer.TryParse(stopVrAt, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, value) OrElse value < 5 OrElse value > 86400 Then Throw New ArgumentException("--lab-stop-vr-at takes 5 to 86400 seconds.")
            result.LabStopVrAt = TimeSpan.FromSeconds(value)
        End If
        Dim recenterAt = Argument(arguments, "--lab-recenter-at", "")
        If recenterAt <> "" Then
            Dim value As Integer
            If Not Integer.TryParse(recenterAt, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, value) OrElse value < 5 OrElse value > 86400 Then Throw New ArgumentException("--lab-recenter-at takes 5 to 86400 seconds.")
            result.LabRecenterAt = TimeSpan.FromSeconds(value)
        End If
        Dim toggleAt = Argument(arguments, "--lab-toggle-vr-at", "")
        If toggleAt <> "" Then
            Dim value As Integer
            If Not Integer.TryParse(toggleAt, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, value) OrElse value < 5 OrElse value > 86400 Then Throw New ArgumentException("--lab-toggle-vr-at takes 5 to 86400 seconds.")
            result.LabToggleVrAt = TimeSpan.FromSeconds(value)
        End If
        Dim seconds = Argument(arguments, "--stop-after", "")
        If seconds <> "" Then
            Dim value As Integer
            If Not Integer.TryParse(seconds, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, value) OrElse value < 10 OrElse value > 86400 Then Throw New ArgumentException("--stop-after takes 10 to 86400 seconds.")
            result.StopAfter = TimeSpan.FromSeconds(value)
        End If
        result.BenchmarkCamera = Argument(arguments, "--benchmark", "")
        If result.BenchmarkCamera <> "" Then
            If Not VrSessionOptions.BenchmarkCameras.Contains(result.BenchmarkCamera) Then Throw New ArgumentException("--benchmark takes " & String.Join(", ", VrSessionOptions.BenchmarkCameras) & ".")
            result.BenchmarkHardwareSettings = Not arguments.Contains("--benchmark-own-settings")
            result.BenchmarkTrack = Argument(arguments, "--track", result.BenchmarkTrack)
            If Not Text.RegularExpressions.Regex.IsMatch(result.BenchmarkTrack, "^[a-z_]{3,32}$") Then Throw New ArgumentException("--track takes a track name such as melbourne.")
            result.BenchmarkWeather = Argument(arguments, "--weather", result.BenchmarkWeather)
            If Not Text.RegularExpressions.Regex.IsMatch(result.BenchmarkWeather, "^[a-z_]{3,16}$") Then Throw New ArgumentException("--weather takes a weather name such as clear or light_rain.")
            result.BenchmarkDriver = Argument(arguments, "--driver", result.BenchmarkDriver)
            If Not Text.RegularExpressions.Regex.IsMatch(result.BenchmarkDriver, "^[a-z_]{3,40}$") Then Throw New ArgumentException("--driver takes a driver name such as sebastian_vettel.")
            result.BenchmarkRepeat = Not arguments.Contains("--once")
            For Each item In {("--cars", 1, 22), ("--laps", 1, 50), ("--grid", 1, 22)}
                Dim text = Argument(arguments, item.Item1, "")
                If text = "" Then Continue For
                Dim value As Integer
                If Not Integer.TryParse(text, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, value) OrElse value < item.Item2 OrElse value > item.Item3 Then Throw New ArgumentException(item.Item1 & " takes " & item.Item2 & " to " & item.Item3 & ".")
                If item.Item1 = "--cars" Then
                    result.BenchmarkCars = value
                ElseIf item.Item1 = "--laps" Then
                    result.BenchmarkLaps = value
                Else
                    result.BenchmarkGridSlot = value
                End If
            Next
        End If
        result.DrivingControlsFile = Argument(arguments, "--driving-controls", "")
        If result.DrivingControlsFile <> "" AndAlso Not Path.IsPathFullyQualified(result.DrivingControlsFile) Then Throw New ArgumentException("--driving-controls takes an absolute path.")
        result.RuntimeManifest = Argument(arguments, "--runtime-manifest", "")
        If result.RuntimeManifest <> "" AndAlso Not Path.IsPathFullyQualified(result.RuntimeManifest) Then Throw New ArgumentException("--runtime-manifest takes an absolute path.")
        Dim window = Argument(arguments, "--window", "")
        If window <> "" Then
            Dim parts = window.Split("x"c)
            Dim width, height As Integer
            If parts.Length <> 2 OrElse Not Integer.TryParse(parts(0), width) OrElse Not Integer.TryParse(parts(1), height) OrElse Not LauncherSettings.VrWindowSizes.Contains((width, height)) Then
                Throw New ArgumentException("--window takes one of " & String.Join(", ", LauncherSettings.VrWindowSizes.Select(Function(s) s.Width & "x" & s.Height)) & ".")
            End If
            result.WindowWidth = width : result.WindowHeight = height
        End If
        For i = 0 To arguments.Length - 2
            If arguments(i) <> "--graphics" Then Continue For
            Dim parts = arguments(i + 1).Split("|"c)
            If parts.Length <> 3 OrElse Not Text.RegularExpressions.Regex.IsMatch(parts(0), "^[a-z_]+(/[a-z_]+)*$") OrElse Not Text.RegularExpressions.Regex.IsMatch(parts(1), "^[A-Za-z][A-Za-z0-9]*$") OrElse Not Text.RegularExpressions.Regex.IsMatch(parts(2), "^[A-Za-z0-9.]{1,16}$") Then
                Throw New ArgumentException("--graphics takes element|attribute|value, such as async_compute|enabled|false.")
            End If
            result.GraphicsChanges.Add(New GraphicsChange With {.Element = parts(0), .Attribute = parts(1), .Applied = parts(2)})
        Next
        For i = 0 To arguments.Length - 2
            If arguments(i) <> "--research-env" Then Continue For
            Dim pair = arguments(i + 1)
            Dim split = pair.IndexOf("="c)
            If split <= 0 OrElse Not pair.StartsWith("F12020VR_RESEARCH_", StringComparison.Ordinal) OrElse pair.Length > 600 Then Throw New ArgumentException("--research-env takes F12020VR_RESEARCH_NAME=value.")
            result.ResearchEnvironment(pair.Substring(0, split)) = pair.Substring(split + 1)
        Next
        Return result
    End Function

    Private Function RunLauncher(context As InstallContext, instance As SingleInstance) As Integer
        ' Setup and uninstall detect a running launcher through this name.
        Dim running As System.Threading.Mutex = Nothing
        Try
            running = New System.Threading.Mutex(False, "Global\F12020VR.Session")
        Catch ex As Exception When TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is System.Threading.WaitHandleCannotBeOpenedException
            ' Installer detection is optional; the launcher does not depend on it.
        End Try
        Try
            ' Choose game folder… closes the window and opens it again for the chosen folder.
            Dim shown As MainForm = Nothing
            instance.Listen(Sub()
                                Try
                                    Dim window = shown
                                    If window IsNot Nothing AndAlso window.IsHandleCreated AndAlso Not window.IsDisposed Then window.BeginInvoke(New Action(AddressOf window.ShowFromBackground))
                                Catch ex As Exception When TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is ObjectDisposedException
                                    ' The launcher is closing.
                                End Try
                            End Sub)
            Do
                Dim switchTo As String
                Using mainWindow As New MainForm(context)
                    shown = mainWindow
                    Application.Run(mainWindow)
                    switchTo = mainWindow.SwitchToGameFolder
                    shown = Nothing
                End Using
                If switchTo Is Nothing Then Exit Do
                context = New InstallContext(switchTo)
            Loop
        Finally
            running?.Dispose()
        End Try
        Return 0
    End Function

    Public Function Argument(args As String(), key As String, fallback As String) As String
        Dim index = Array.IndexOf(args, key)
        If index < 0 Then Return fallback
        If index + 1 >= args.Length OrElse args(index + 1).StartsWith("--", StringComparison.Ordinal) Then Throw New ArgumentException("Missing value for " & key)
        Return args(index + 1)
    End Function
End Module
