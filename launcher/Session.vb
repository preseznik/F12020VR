Imports System.Threading

Public Module Session
    ' Adapted from DIRT3VR launcher/Session.vb (0bb2fdf). F1 2020 accepts this direct start with SteamAppId set
    ' (2026-12-01 runs); Steam must be running.
    ' The DX12 executable unless told otherwise: the DX11 renderer loses its device loading a track with current NVIDIA
    ' drivers (ProJict b7916be0), so F1 2020 starts in DX12 for play and VR; DX11 only for the camera research.
    Public Function DesktopStartInfo(context As InstallContext, Optional executable As String = InstallContext.Dx12ExecutableName) As ProcessStartInfo
        Dim start As New ProcessStartInfo(Path.Combine(context.GameRoot, executable)) With {.UseShellExecute = False, .WorkingDirectory = context.GameRoot}
        For Each key In start.Environment.Keys.Where(Function(k) k.StartsWith("F12020VR_", StringComparison.OrdinalIgnoreCase)).ToArray()
            start.Environment.Remove(key)
        Next
        start.Environment.Remove("XR_RUNTIME_JSON")
        start.Environment("SteamAppId") = InstallContext.SteamAppId
        start.Environment("SteamGameId") = InstallContext.SteamAppId
        Return start
    End Function

    ' A desktop launch changes no game files, so it needs no recovery journal.
    Public Function LaunchDesktop(context As InstallContext, settings As LauncherSettings) As Process
        context.RequireClosed() : context.ValidateGame()
        Dim files As New SessionFiles(context)
        If files.Pending Then Throw New IOException("Files from a VR session have not been restored yet. Choose Restore original files first.")
        For Each name In SessionFiles.ProxyNames
            If File.Exists(files.ProxyPathFor(name)) AndAlso Package.ProxyHashes(context).Contains(SafeFiles.Hash(files.ProxyPathFor(name))) Then
                Throw New IOException("F12020VR's proxy is still in the game folder. Choose Restore original files first.")
            End If
        Next
        settings.Save(context)
        Dim game = Process.Start(DesktopStartInfo(context))
        Try
            If game Is Nothing Then Throw New IOException("F1 2020 could not start.")
            WriteLaunchStatus(context, "starting", "Waiting for the rendered game window.", game.Id, DateTime.UtcNow)
            Return game
        Catch
            game?.Dispose()
            Throw
        End Try
    End Function

    Public Sub WriteLaunchStatus(context As InstallContext, stage As String, message As String,
                                 processId As Integer, requestedUtc As DateTime,
                                 Optional exitCode As Integer? = Nothing, Optional windowClass As String = "", Optional mode As String = "desktop")
        Try
            SafeFiles.SaveJson(Path.Combine(context.UserRoot, "logs", "last-launch.json"),
                               New With {.schema = 1, .mode = mode, .stage = stage, .requestedUtc = requestedUtc,
                                         .updatedUtc = DateTime.UtcNow, .processId = processId, .gameRoot = context.GameRoot,
                                         .exitCode = exitCode, .windowClass = windowClass, .message = message})
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' Logging must not misreport or stop an already-started game.
        End Try
    End Sub
End Module

' What the VR session process reports to the window that started it (session.json). From DiRT2VR
' launcher/Session.vb SessionStatus (05d3cf9), with F1 2020's fields.
Public Class SessionStatus
    Public Property State As String = ""
    Public Property Message As String = ""
    ' The session process (F12020VR.exe --launch), not the game.
    Public Property ProcessId As Integer
    Public Property GameProcessId As Integer
    Public Property StartupMessage As String = ""
    Public Property GameWindowReady As Boolean
    Public Property WindowClass As String = ""
    Public Property LogFolder As String = ""
    Public Property ErrorDetails As String = ""
    ' Why F1 2020 runs without F12020VR (RendererLoad.Diagnose, once its window exists); "" when the proxy loaded.
    Public Property RendererMessage As String = ""
    ' Stop VR's request file (SessionRequests), "" for sessions without it (Launch on the monitor, research sessions).
    Public Property StopVrPath As String = ""
    Public Property UpdatedUtc As DateTime = DateTime.UtcNow

    Public Shared Function PathFor(context As InstallContext) As String
        Return IO.Path.Combine(context.UserRoot, "session.json")
    End Function

    Public Sub Save(path As String)
        SafeFiles.NoLinks(path)
        Directory.CreateDirectory(IO.Path.GetDirectoryName(path))
        Dim temporary = path & "." & Guid.NewGuid().ToString("N") & ".tmp"
        Try
            Using stream As New FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None)
                System.Text.Json.JsonSerializer.Serialize(stream, Me, SafeFiles.JsonOptions)
                stream.Flush(True)
            End Using
            ' Replace works while the launcher window is reading the file.
            If File.Exists(path) Then File.Replace(temporary, path, Nothing) Else File.Move(temporary, path)
        Finally
            If File.Exists(temporary) Then File.Delete(temporary)
        End Try
    End Sub

    Public Shared Function Read(path As String) As SessionStatus
        Try
            Using stream As New FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite Or FileShare.Delete)
                Return System.Text.Json.JsonSerializer.Deserialize(Of SessionStatus)(stream, SafeFiles.JsonOptions)
            End Using
        Catch ex As FileNotFoundException
            Return Nothing
        Catch ex As DirectoryNotFoundException
            Return Nothing
        Catch ex As IOException When (ex.HResult And &HFFFF) = 32 OrElse (ex.HResult And &HFFFF) = 33
            Return Nothing ' Replace holds the new file briefly; the next poll reads it.
        Catch ex As System.Text.Json.JsonException
            Return Nothing
        End Try
    End Function
End Class

' Options for one VR session; the command line (F12020VR.exe --launch) fills them.
Public Class VrSessionOptions
    ' The research proxy of a development build (payload/research), with the F12020VR_RESEARCH_* switches below.
    Public Property Research As Boolean
    Public Property ResearchEnvironment As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)
    ' Lab runs: close the game after this long (Nothing: when the player closes it).
    Public Property StopAfter As TimeSpan?
    ' Lab runs: the native diagnostics log even when the launcher's logging is off.
    Public Property Diagnostics As Boolean
    ' Lab runs: another OpenXR runtime manifest (xr-sim, for one) and window size for this session only; the saved
    ' settings stay as they are.
    Public Property RuntimeManifest As String = ""
    Public Property WindowWidth As Integer
    Public Property WindowHeight As Integer
    ' Head-tracked stereo for the main view (ProJict 67f01b81): the launcher's 3D setting, or True / False from the
    ' lab's --stereo / --flat.
    Public Property Stereo As Boolean?
    ' Lab runs: the stock DX12 executable with the session's journaled files but no proxy and no headset, for
    ' comparing the two renderers (ProJict b7916be0).
    Public Property LabDx12 As Boolean
    ' Lab runs: extra graphics settings for this session only, journaled and restored like the display.
    Public Property GraphicsChanges As New List(Of GraphicsChange)
    ' Lab runs in the background: the game hands the foreground back to the window that had it (F12020VR_LAB_BACKGROUND).
    Public Property Background As Boolean
    ' Lab runs: the headset's screen image is read back a few times and saved as BMPs in the session's log folder
    ' (F12020VR_LAB_CAPTURE); xr-sim cannot capture D3D12 images itself.
    Public Property LabCapture As Boolean
    ' Lab runs: the game pauses when it loses focus, as without F12020VR (a background lab race then opens the pause menu).
    Public Property NoBackgroundPlay As Boolean
    ' Launch VR in the window (--confirm-addons): an OpenXR add-on that stops the headset check is named in the VR
    ' compatibility question (Disable and retry). A launch from a shell reports it instead.
    Public Property ConfirmAddOns As Boolean
    ' Lab runs: the session asks the renderer to recenter this long after the game started, as a bound controller or
    ' wheel button would (--lab-recenter-at; launcher/SessionControls.vb).
    Public Property LabRecenterAt As TimeSpan?
    ' Lab runs: a Toggle VR request as a bound controller or wheel button makes, that long after the game started
    ' (--lab-toggle-vr-at; launcher/SessionControls.vb).
    Public Property LabToggleVrAt As TimeSpan?
    ' Lab runs: Stop VR as the launcher's button makes it, that long after the game started (--lab-stop-vr-at; SessionRequests).
    Public Property LabStopVrAt As TimeSpan?
    ' Lab runs: Graphics > Performance switched on for this session only.
    Public Property LighterReflections As Boolean
    Public Property SharedOncePerPair As Boolean
    ' Lab runs: once per pair switched off for this session only (--no-shared-once-per-pair).
    Public Property NoSharedOncePerPair As Boolean
    ' Lab runs: the 3D render scale for this session only (50-150 %).
    Public Property RenderScale As Integer
    ' Lab runs: the 3D field of view for this session only (percent, 0 = the saved one), and helmet view.
    Public Property FieldOfView As Integer
    Public Property HelmetView As Boolean
    ' Normal Launch with F12020VR's game changes (ProJict 8f2c8569): the proxy without VR (--desktop).
    Public Property Desktop As Boolean
    ' Lab runs: the parts kept flat for this session only ("car,cinematic", "none"; Nothing = the saved choices).
    Public Property FlatViews As String
    ' Lab runs: Steady camera in VR on or off for this session only (Nothing = the saved choice).
    Public Property SteadyCamera As Boolean?
    ' Lab runs: Graphics > VR rendering > Upscaling (FSR 1) on or off for this session only (Nothing = the saved choice).
    Public Property Upscale As Boolean?
    ' --antialiasing: Graphics > Anti-aliasing in 3D for this session only ("" keeps the saved one).
    Public Property AntiAliasing As String = ""
    ' Lab runs: DLSS's mode ("quality", "balanced", "performance", "ultra_performance") and sharpening (0-100, -1 = the
    ' saved choice) for this session only.
    Public Property DlssMode As String = ""
    Public Property DlssSharpness As Integer = -1
    ' Lab runs: frame generation ("off", "2x"; "" = off) for this session only (docs/research/frame-generation.md).
    Public Property FrameGeneration As String = ""
    ' Lab runs: Settings > Diagnostics > FPS, GPU + CPU usage for this session only ("off", "follow", "fixed"; "" = the saved choice).
    Public Property PerformanceDisplay As String = ""
    ' Lab runs: Graphics > VR screen for this session only, distance in cm and size in % (0 = the saved choices).
    Public Property ScreenDistanceCm As Integer
    Public Property ScreenSize As Integer
    ' Lab runs: Controls > Driving > Cockpit steering wheel for this session only ("" and 0 = the saved choices).
    Public Property CockpitWheel As String = ""
    Public Property WheelRotation As Integer
    ' Lab runs: a VR quality preset for this session only ("game" for the game's own settings, "" = the saved choices).
    Public Property QualityPreset As String = ""
    ' Lab runs: straight into a race through F1 2020's benchmark mode with this onboard camera ("" = the menus).
    Public Shared ReadOnly BenchmarkCameras As String() = {"cockpit", "chase", "chase_far", "nose", "pod", "replay", "cycle"}
    Public Property BenchmarkCamera As String = ""
    Public Property BenchmarkTrack As String = "melbourne"
    Public Property BenchmarkWeather As String = "clear"
    Public Property BenchmarkCars As Integer = 20
    Public Property BenchmarkLaps As Integer = 1
    Public Property BenchmarkHardwareSettings As Boolean = True
    ' Lab runs: Launcher > Session's launch mode for this session only ("normal", "practice", "race"; "" = the saved one).
    Public Property LaunchMode As String = ""
    ' Lab runs: the direct start's track and weather for this session only ("" = the saved ones).
    Public Property DirectTrack As String = ""
    Public Property DirectWeather As String = ""
    ' Lab runs: Launcher > Difficulty and assists for this session only (DirectAssists.Apply; "" = the saved ones).
    Public Property Assists As String = ""
    Public Property BenchmarkDriver As String = "sebastian_vettel"
    Public Property BenchmarkGridSlot As Integer = 10
    Public Property BenchmarkRepeat As Boolean = True
    ' Lab runs: a driving controls file (driving-controls.json's format) for this session instead of the saved one.
    Public Property DrivingControlsFile As String = ""

    ' The benchmark file for these options, or Nothing without one.
    Public Function BenchmarkFile() As Byte()
        If BenchmarkCamera = "" Then Return Nothing
        Return SessionFiles.LabBenchmark(BenchmarkCamera, BenchmarkTrack, BenchmarkWeather, BenchmarkCars, BenchmarkLaps, BenchmarkHardwareSettings, BenchmarkDriver, BenchmarkGridSlot, BenchmarkRepeat)
    End Function

    ' session.txt's benchmark line.
    Public Function BenchmarkText() As String
        If BenchmarkCamera = "" Then Return ""
        Return BenchmarkCamera & " " & BenchmarkTrack & " " & BenchmarkWeather & " cars=" & BenchmarkCars & " laps=" & BenchmarkLaps &
               " driver=" & BenchmarkDriver & " grid=" & BenchmarkGridSlot & If(BenchmarkRepeat, " repeat", " once")
    End Function
End Class

' One VR session, owned by a separate F12020VR.exe --launch process (DiRT2VR's design, 05d3cf9): it checks the
' headset, journals and prepares the session files, starts F1 2020, waits until every F1 2020 process has closed and
' restores the files, also when the launcher window was closed meanwhile.
Public Class VrSession
    ' Held while a session or a file restore runs; Global\F12020VR.Session only marks a running launcher for Setup.
    Public Const LockName As String = "Global\F12020VR.SessionOwner"
    Private ReadOnly context As InstallContext
    Private ReadOnly options As VrSessionOptions
    Private ReadOnly status As New SessionStatus With {.ProcessId = Environment.ProcessId}

    Public Sub New(value As InstallContext, Optional sessionOptions As VrSessionOptions = Nothing)
        context = value : options = If(sessionOptions, New VrSessionOptions())
    End Sub

    ' Whether a session or restore holds the lock now (another process).
    Public Shared Function Running() As Boolean
        Try
            Using guard = Mutex.OpenExisting(LockName)
                Return True
            End Using
        Catch ex As WaitHandleCannotBeOpenedException
            Return False
        Catch ex As UnauthorizedAccessException
            Return True
        End Try
    End Function

    ' Runs action while holding the session lock, or refuses when another session or restore has it.
    Public Shared Sub Exclusive(action As Action)
        Using guard As New Mutex(False, LockName)
            Dim held As Boolean
            Try
                held = guard.WaitOne(0)
            Catch ex As AbandonedMutexException
                held = True
            End Try
            If Not held Then Throw New IOException("An F12020VR session or file restore is already running.")
            Try
                action()
            Finally
                guard.ReleaseMutex()
            End Try
        End Using
    End Sub

    ' Restores whatever an interrupted session left, through the file worker for the game folder, and SteamVR's desktop
    ' theater. A note when the theater stayed off (SteamVR not running): its journal waits for the next restore.
    Public Shared Function Restore(context As InstallContext) As String
        Dim files As New SessionFiles(context)
        Dim expected = "", name = SessionFiles.Dx12Proxy
        If files.Pending Then
            Dim journal = SafeFiles.ReadJson(Of SessionJournal)(files.JournalPath)
            expected = journal.ProxyHash : name = journal.ProxyName
        End If
        files.Recover(Sub() Worker.Invoke(context, "remove-proxy", expectedHash:=expected, proxyName:=name))
        Return SteamVrTheater.RestorePending(context)
    End Function

    Private Sub Report(state As String, message As String, Optional failure As Exception = Nothing)
        status.State = state : status.Message = message : status.UpdatedUtc = DateTime.UtcNow
        status.ErrorDetails = If(failure Is Nothing, "", failure.ToString())
        Try
            status.Save(SessionStatus.PathFor(context))
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' The window then reports the session process's exit instead.
        End Try
        Console.WriteLine(state & ": " & message)
    End Sub

    ' A session's last report, after the renderer explanation when the game ran without F12020VR.
    Private Function Ended(message As String) As String
        Return If(status.RendererMessage <> "", status.RendererMessage & " " & message, message)
    End Function

    Private Sub Progress(message As String, Optional state As String = "Preparing")
        status.StartupMessage = message
        Report(state, message)
    End Sub

    ' The VR compatibility question for Launch VR, shown by this process in front of the launcher window (which lets it
    ' take the foreground); the launch progress says what it waits for.
    Private Function AskAboutAddOns(request As VrLayerRecoveryRequest, settings As LauncherSettings) As VrLayerRecoveryChoice
        Progress("An OpenXR add-on stops VR from starting. Answer the VR compatibility question to continue…", "Checking")
        Dim choice = VrLayerRecoveryForm.ConfirmFromSession(request, settings.ModernInterface, AddOnQuestion)
        If choice IsNot Nothing AndAlso choice.Retry Then Progress("Checking the headset again with the add-on turned off…", "Checking")
        Return choice
    End Function

    ' The tests answer the question instead of the dialog.
    Public Shared Property AddOnQuestion As Func(Of VrLayerRecoveryRequest, VrLayerRecoveryChoice)

    Public Sub Run()
        Exclusive(AddressOf RunLocked)
    End Sub

    Private Sub RunLocked()
        Dim files As New SessionFiles(context)
        Try
            Progress("Checking the game installation…", "Checking")
            context.ValidateGame() : context.RequireClosed()
            If files.Pending Then
                Progress("Restoring files from an interrupted session…", "Restoring")
                Restore(context)
            End If
            Dim settings = LauncherSettings.Load(context)
            ' What the in-game menu saved last time (the launcher window takes it in too when it sees a session end).
            If settings.ImportMenuFiles(context) Then settings.Save(context)
            If options.LaunchMode <> "" Then settings.LaunchMode = options.LaunchMode
            If options.DirectTrack <> "" Then settings.DirectTrack = options.DirectTrack
            If options.DirectWeather <> "" Then settings.DirectWeather = options.DirectWeather
            If options.Assists <> "" Then DirectAssists.Apply(settings, options.Assists)
            If options.LabDx12 Then
                RunStockDx12(files, settings)
                Return
            End If
            If options.Desktop Then
                RunDesktop(files, settings)
                Return
            End If
            If options.RuntimeManifest <> "" Then settings.RuntimeMode = "other" : settings.OtherRuntimeManifest = options.RuntimeManifest
            If options.WindowWidth > 0 Then settings.VrWindowWidth = options.WindowWidth : settings.VrWindowHeight = options.WindowHeight
            If options.RenderScale > 0 Then settings.VrRenderScale = options.RenderScale
            If options.HelmetView Then settings.VrHelmetView = True
            If options.FieldOfView > 0 Then settings.VrFieldOfView = options.FieldOfView
            If options.SteadyCamera.HasValue Then settings.VrSteadyCamera = options.SteadyCamera.Value
            If options.Upscale.HasValue Then settings.VrUpscale = options.Upscale.Value
            If options.AntiAliasing <> "" Then settings.VrAntiAliasing = options.AntiAliasing
            If options.DlssMode <> "" Then settings.VrDlssMode = options.DlssMode
            If options.DlssSharpness >= 0 Then settings.VrDlssSharpness = options.DlssSharpness
            If options.PerformanceDisplay <> "" Then settings.PerformanceDisplay = options.PerformanceDisplay
            If options.ScreenDistanceCm > 0 Then settings.VrScreenDistanceCm = options.ScreenDistanceCm : settings.VrScreenSize = options.ScreenSize
            If options.CockpitWheel <> "" Then settings.CockpitWheel = options.CockpitWheel
            If options.WheelRotation > 0 Then settings.WheelRotation = options.WheelRotation
            If options.FlatViews IsNot Nothing Then
                settings.Vr3dCarViews = Not options.FlatViews.Split(","c).Contains("car") : settings.Vr3dCinematic = Not options.FlatViews.Split(","c).Contains("cinematic")
            End If
            If options.QualityPreset = "game" Then settings.VrGraphicsQuality = New Dictionary(Of String, String)
            If options.QualityPreset <> "" AndAlso options.QualityPreset <> "game" Then settings.VrGraphicsQuality = New Dictionary(Of String, String)(GraphicsCatalog.Current.PresetById(options.QualityPreset).Values)
            If options.LighterReflections Then settings.LighterReflections = True
            If options.SharedOncePerPair Then settings.SharedOncePerPair = True
            If options.NoSharedOncePerPair Then settings.SharedOncePerPair = False
            If options.FrameGeneration <> "" Then settings.FrameGeneration = options.FrameGeneration = "2x"
            settings.Validate()
            ' The game inherits this process's image-load rule: refuse before the headset check and any file change if it
            ' would skip F12020VR's proxy (RendererLoad).
            Dim blocked = RendererLoad.LaunchBlock(context, If(options.Research, InstallContext.ExecutableName, InstallContext.Dx12ExecutableName),
                                                   Package.ProxyName(If(options.Research, Package.ResearchProxyPayload, Package.ProxyPayload)))
            If blocked <> "" Then Throw New IOException(blocked)
            Dim runtime = VrRuntime.Resolve(settings.RuntimeMode, settings.SteamRuntimeManifest, settings.VdxrRuntimeManifest, settings.OtherRuntimeManifest)
            Progress("Checking " & runtime.Name & " and the headset…", "Checking")
            ' OpenXR add-ons (ReShade, OBS Mirror): the remembered ones stay off while their registration is unchanged, and
            ' one that stops the check is turned off for F1 2020 only with the player's approval (DIRT3VR's preflight).
            Dim confirm As Func(Of VrLayerRecoveryRequest, VrLayerRecoveryChoice) = Nothing
            If options.ConfirmAddOns Then confirm = Function(request) AskAboutAddOns(request, settings)
            Dim preflight = VrLayerPreflight.ReadHeadsetAsync(context, Function(bypasses) VrRuntime.ReadHeadsetAsync(context, settings, selectedRuntime:=runtime, layers:=bypasses), confirm).GetAwaiter().GetResult()
            Dim headset = preflight.Headset, layers = preflight.Bypasses
            ' Stereo copies each eye's game frame 1:1 into the headset (D3D12 copies don't scale), so the game renders at the
            ' headset's per-eye size times the render scale, cropped by the 3D field of view (the eyes' views are cropped to
            ' match). The virtual screen keeps the chosen window size.
            Dim stereo = options.Stereo.GetValueOrDefault(settings.VrStereo)
            ' Graphics > Quality: what the session runs with, the game's own settings with the VR choices over them.
            Dim quality = GraphicsCatalog.Current.Effective(GraphicsCatalog.Current.ReadGame(context), settings.VrGraphicsQuality)
            Dim scene = If(stereo, headset.CroppedSceneSize(headset.EffectiveScale(settings.VrRenderScale), settings.VrFovWidth(), settings.VrFovHeight()),
                           New System.Drawing.Size(settings.VrWindowWidth, settings.VrWindowHeight))
            ' Lab only (F12020VR_RESEARCH_SCENE_WIDTH, percent; docs/research/foveated-rendering.md): a wider 3D scene for
            ' F12020VR_RESEARCH_TAA_EYES=matched, whose eyes see the union of both horizontal extents, so each eye keeps
            ' its pixel density across.
            ' Graphics > VR rendering > Upscaling: FSR 1 fills eye images of the 100 % size from the smaller scene.
            Dim upscale = If(stereo AndAlso settings.VrUpscale, headset.UpscaleSize(settings.VrRenderScale, settings.VrFovWidth(), settings.VrFovHeight()), Nothing)
            ' Graphics > Anti-aliasing in 3D, TAA or DLSS: both eyes render the union of their horizontal fields of view, the
            ' scene that much wider (EyeFov, from this headset's last session; the eye's own width before one has run).
            Dim matched = stereo AndAlso LauncherSettings.MatchesEyes(settings.VrAntiAliasing)
            Dim matchedWidth = 1.0, matchedFrom = ""
            If matched Then
                Dim learned = EyeFov.Load(context, EyeFov.HeadsetName(headset.Summary(settings.VrRenderScale, settings.VrFovWidth(), settings.VrFovHeight())))
                If learned.HasValue Then matchedWidth = learned.Value.Width : matchedFrom = Path.GetFileName(learned.Value.Folder)
                If matchedWidth > 1.0 Then
                    scene = New System.Drawing.Size(Math.Min(HeadsetResolution.MaximumDimension, CInt(Math.Round(scene.Width * matchedWidth))), scene.Height)
                    HeadsetResolution.ValidateSceneSize(scene.Width, scene.Height)
                    If upscale.HasValue Then upscale = New System.Drawing.Size(Math.Min(HeadsetResolution.MaximumDimension, CInt(Math.Round(upscale.Value.Width * matchedWidth))), upscale.Value.Height)
                End If
            End If
            Dim sceneWidth As String = Nothing
            If stereo AndAlso options.ResearchEnvironment.TryGetValue("F12020VR_RESEARCH_SCENE_WIDTH", sceneWidth) Then
                Dim percent As Integer
                If Not Integer.TryParse(sceneWidth, percent) OrElse percent < 100 OrElse percent > 150 Then Throw New IOException("F12020VR_RESEARCH_SCENE_WIDTH takes 100 to 150 (percent).")
                scene = New System.Drawing.Size(scene.Width * percent \ 100, scene.Height)
                HeadsetResolution.ValidateSceneSize(scene.Width, scene.Height)
                If upscale.HasValue Then upscale = New System.Drawing.Size(Math.Min(HeadsetResolution.MaximumDimension, upscale.Value.Width * percent \ 100), upscale.Value.Height)
            End If
            Dim logFolder = CreateLogFolder()
            status.LogFolder = logFolder
            Dim payload = If(options.Research, Package.ResearchProxyPayload, Package.ProxyPayload)
            Dim proxyHash = SafeFiles.Hash(Package.Verified(context, payload))
            File.WriteAllLines(Path.Combine(logFolder, "session.txt"), {
                "launcher=" & BuildInfo.Version & " " & BuildInfo.Channel, "game=" & context.GameRoot, "runtime=" & runtime.Mode & " " & runtime.ManifestPath,
                "headset=" & headset.Summary(settings.VrRenderScale, settings.VrFovWidth(), settings.VrFovHeight()).Replace(Environment.NewLine, " "), "proxy=" & payload & " " & proxyHash,
                "window=" & settings.VrWindowWidth & "x" & settings.VrWindowHeight, "scene=" & scene.Width & "x" & scene.Height, "disabled_api_layers=" & String.Join(",", layers.Select(Function(l) l.LayerName)), "api_layer_warning=" & preflight.Warning,
                "research=" & String.Join(" ", options.ResearchEnvironment.Select(Function(p) p.Key & "=" & p.Value)), "stop_after_s=" & If(options.StopAfter.HasValue, CInt(options.StopAfter.Value.TotalSeconds).ToString(), ""),
                "stereo=" & If(stereo, "1", "0"), "flat_views=" & If(stereo, settings.FlatViewsEnvironment(), ""), "steady_camera=" & If(settings.VrSteadyCamera, "1", "0"), "cockpit_wheel=" & settings.CockpitWheel & If(settings.CockpitWheel = "follow", " " & settings.WheelRotation, ""), "hud=" & settings.HudEnvironment(), "seat=" & settings.SeatEnvironment(), "skip_videos=" & If(settings.SkipIntroVideos, "1", "0"),
                "matched_eyes=" & If(matched, matchedWidth.ToString("0.000", Globalization.CultureInfo.InvariantCulture) & " " & If(matchedFrom = "", "unlearned", matchedFrom), ""),
                "lighter_reflections=" & If(stereo AndAlso settings.LighterReflections, "1", "0"), "shared_once_per_pair=" & If(stereo AndAlso settings.SharedOncePerPair, "1", "0"), "vr_antialiasing=" & If(stereo, settings.VrAntiAliasing, ""),
                "dlss_mode=" & If(stereo AndAlso settings.VrAntiAliasing = "dlss", settings.VrDlssMode, ""), "dlss_sharpness=" & If(stereo AndAlso settings.VrAntiAliasing = "dlss", settings.VrDlssSharpness.ToString(Globalization.CultureInfo.InvariantCulture), ""),
                "vr_quality=" & GraphicsCatalog.Current.Format(quality), "vr_quality_choices=" & GraphicsCatalog.Current.Format(settings.VrGraphicsQuality),
                "render_scale=" & settings.VrRenderScale, "frame_generation=" & If(stereo AndAlso settings.FrameGeneration, "2x", "off"), "fsr=" & If(upscale.HasValue, upscale.Value.Width & "x" & upscale.Value.Height, ""), "fov=" & If(stereo, settings.VrFovWidth() & "x" & settings.VrFovHeight(), ""), "lab_capture=" & If(options.LabCapture, "1", "0"),
                "performance_display=" & If(stereo, settings.PerformanceDisplay, "off"), "vr_screen=" & settings.ScreenEnvironment(),
                "graphics=" & String.Join(" ", options.GraphicsChanges.Select(Function(c) c.Element & "|" & c.Attribute & "|" & c.Applied)),
                "benchmark=" & options.BenchmarkText()})
            Progress("Preparing game files…")
            ' The lab's benchmark, or the player's direct start (Launcher > Session).
            Dim direct = options.BenchmarkCamera = "" AndAlso settings.LaunchMode <> "normal"
            Dim benchmark = If(options.BenchmarkFile(), DirectStart.File(settings))
            Dim resultsBefore = DirectStart.ResultFiles(context)
            Dim startedUtc = DateTime.UtcNow
            File.AppendAllLines(Path.Combine(logFolder, "session.txt"), {"direct_start=" & If(direct, settings.LaunchMode & " " & settings.DirectTrack & " " & settings.DirectWeather & " " & settings.DirectDriver &
                                                                                            " laps=" & settings.DirectLaps & " cars=" & DirectStart.Grid(settings).Cars & " grid=" & DirectStart.Grid(settings).Slot & " camera=" & settings.DirectCamera & If(settings.DirectRepeat, " repeat", " once"), ""),
                                                                                     "direct_assists=" & If(direct, DirectAssists.Environment(settings), "")})
            ' Controls > Driving > Controller rumble (RumbleLaunch): the session's UDP telemetry, when it needs turning on.
            Dim telemetry = RumbleLaunch.Plan(RumbleLaunch.ReadGraphics(context), settings)
            File.AppendAllLines(Path.Combine(logFolder, "session.txt"), {"rumble=" & RumbleLaunch.Summary(settings, telemetry)})
            ' VR runs the DX12 executable with dxgi.dll; research sessions keep the DX11 one, whose RVAs the research uses.
            Dim proxyName = Package.ProxyName(payload)
            Dim presets = DrivingPresets(benchmark IsNot Nothing, logFolder)
            files.Prepare(proxyHash, Package.ProxyHashes(context), SessionFiles.Merge(SessionFiles.VrDisplay(scene.Width, scene.Height, stereo, stereo AndAlso settings.LighterReflections,
                                                                                                      settings.VrGraphicsQuality, quality, settings.VrAntiAliasing).Concat(RumbleLaunch.SessionChanges(telemetry)).Concat(options.GraphicsChanges)),
                          Sub() Worker.Invoke(context, "install-proxy", payload:=payload), benchmark, proxyName, presets)
            ' SteamVR's automatic desktop theater off for the session (SteamVrTheater, DIRT3VR's); put back by Restore.
            Dim theater = SteamVrTheater.Suppress(context, runtime)
            File.AppendAllLines(Path.Combine(logFolder, "session.txt"), {"steamvr_theater=" & If(runtime.Mode <> "steamvr", "", If(theater <> "", theater, If(SteamVrTheater.Pending(context), "off for the session", "already off")))})
            Dim start = Session.DesktopStartInfo(context, If(options.Research, InstallContext.ExecutableName, InstallContext.Dx12ExecutableName))
            start.Environment("F12020VR_ACTIVE") = "1"
            ' The game keeps running without focus: the headset software, alt+tab or a lab run in the background.
            If Not options.NoBackgroundPlay Then start.Environment("F12020VR_BACKGROUND_PLAY") = "1"
            If options.Background Then start.Environment("F12020VR_LAB_BACKGROUND") = "1"
            If options.LabCapture Then start.Environment("F12020VR_LAB_CAPTURE") = "1"
            If settings.SkipIntroVideos Then start.Environment("F12020VR_SKIP_MOVIES") = "1"
            If stereo AndAlso settings.SharedOncePerPair Then start.Environment("F12020VR_SHARED_ONCE_PER_PAIR") = "1"
            If matched Then start.Environment("F12020VR_MATCHED_EYES") = "1" Else start.Environment.Remove("F12020VR_MATCHED_EYES")
            start.Environment("F12020VR_DIAGNOSTICS") = If(settings.DiagnosticLogging OrElse options.Diagnostics OrElse options.Research, "1", "0")
            start.Environment("F12020VR_LOG_DIR") = logFolder
            start.Environment("XR_RUNTIME_JSON") = runtime.ManifestPath
            ' The seated screen's recenter key ("key modifiers") and whether recentering also levels pitch and roll.
            start.Environment("F12020VR_RECENTER_KEY") = String.Format(Globalization.CultureInfo.InvariantCulture, "{0} {1}", settings.RecenterKey, settings.RecenterModifiers)
            start.Environment("F12020VR_RECENTER_TILT") = If(settings.RecenterKeepLevel, "0", "1")
            ' Steady camera in VR: the game's own camera movement and shakes off, in 3D and on the virtual screen alike.
            start.Environment("F12020VR_STEADY_CAMERA") = If(settings.VrSteadyCamera, "1", "0")
            ' Graphics > VR screen: the virtual screen's width and distance (src/screen_settings.h Placement).
            start.Environment("F12020VR_SCREEN") = settings.ScreenEnvironment()
            ' Settings > Diagnostics > FPS, GPU + CPU usage: the headset's strip in 3D (src/screen_vr12.cpp).
            If stereo AndAlso settings.PerformanceDisplay <> "off" Then start.Environment("F12020VR_PERFORMANCE_DISPLAY") = settings.PerformanceDisplay
            ' Controls > Driving > Cockpit steering wheel: Follow turns the cockpit wheel with the real one (src/cockpit_wheel.h).
            Dim rotation = settings.WheelRotationEnvironment()
            If rotation <> "" Then
                start.Environment("F12020VR_WHEEL_ROTATION") = rotation
            Else
                start.Environment.Remove("F12020VR_WHEEL_ROTATION")
            End If
            ' The Toggle VR key (F6 unless the player chose another or none): 3D or the virtual screen during a 3D session.
            If settings.ToggleVrKey <> 0 Then
                start.Environment("F12020VR_TOGGLE_KEY") = String.Format(Globalization.CultureInfo.InvariantCulture, "{0} {1}", settings.ToggleVrKey, settings.ToggleVrModifiers)
            Else
                start.Environment.Remove("F12020VR_TOGGLE_KEY")
            End If
            If benchmark IsNot Nothing Then start.ArgumentList.Add("-benchmark") : start.ArgumentList.Add(SessionFiles.LabFileName)
            ' The direct start: the benchmark's followed car stays the player's (src/direct_start.h).
            If direct Then start.Environment("F12020VR_DIRECT_START") = "1" Else start.Environment.Remove("F12020VR_DIRECT_START")
            DirectAssists.Configure(start, settings, direct)
            RumbleLaunch.Configure(start, settings, telemetry)
            SessionPresets.Configure(start, presets)
            If stereo Then
                start.Environment("F12020VR_STEREO") = "1"
                start.Environment("F12020VR_HUD") = settings.HudEnvironment()
                start.Environment("F12020VR_SEAT") = settings.SeatEnvironment()
                start.Environment("F12020VR_FLAT_VIEWS") = settings.FlatViewsEnvironment()
                start.Environment("F12020VR_SCENE") = String.Format(Globalization.CultureInfo.InvariantCulture, "{0}x{1}", scene.Width, scene.Height)
                ' For the session's performance summary (Recommend for this PC): the headset's size and the scale really used.
                start.Environment("F12020VR_HEADSET_WIDTH") = headset.Width.ToString(Globalization.CultureInfo.InvariantCulture)
                start.Environment("F12020VR_HEADSET_HEIGHT") = headset.Height.ToString(Globalization.CultureInfo.InvariantCulture)
                start.Environment("F12020VR_VR_RENDER_SCALE") = headset.EffectiveScale(settings.VrRenderScale).ToString(Globalization.CultureInfo.InvariantCulture)
            End If
            If upscale.HasValue Then
                start.Environment("F12020VR_FSR") = String.Format(Globalization.CultureInfo.InvariantCulture, "{0}x{1}", upscale.Value.Width, upscale.Value.Height)
            Else
                start.Environment.Remove("F12020VR_FSR")
            End If
            ' Graphics > Anti-aliasing in 3D > DLSS mode and sharpening (src/dlss_settings.h): 3D sessions with DLSS.
            Dim dlss = stereo AndAlso settings.VrAntiAliasing = "dlss"
            If dlss Then
                start.Environment("F12020VR_DLSS_MODE") = settings.VrDlssMode
                start.Environment("F12020VR_DLSS_SHARPNESS") = settings.VrDlssSharpness.ToString(Globalization.CultureInfo.InvariantCulture)
            Else
                start.Environment.Remove("F12020VR_DLSS_MODE") : start.Environment.Remove("F12020VR_DLSS_SHARPNESS")
            End If
            ' Graphics > Performance > Frame generation: the game renders half the headset's rate in 3D.
            If stereo AndAlso settings.FrameGeneration Then
                start.Environment("F12020VR_FRAME_GENERATION") = "2x"
            Else
                start.Environment.Remove("F12020VR_FRAME_GENERATION")
            End If
            ' The 3D field of view (DIRT3VR's contract): only a share under 100 % is passed, and only for 3D.
            For Each item In {("F12020VR_VR_FOV_WIDTH", settings.VrFovWidth()), ("F12020VR_VR_FOV_HEIGHT", settings.VrFovHeight())}
                If stereo AndAlso item.Item2 < 100 Then
                    start.Environment(item.Item1) = item.Item2.ToString(Globalization.CultureInfo.InvariantCulture)
                Else
                    start.Environment.Remove(item.Item1)
                End If
            Next
            VrApiLayers.Configure(start, layers)
            ' The research switches (F12020VR_RESEARCH_*), for the DX11 research proxy and the DX12 proxy alike.
            If options.ResearchEnvironment.Count > 0 Then
                For Each pair In options.ResearchEnvironment
                    start.Environment(pair.Key) = pair.Value
                Next
            End If
            ' Controls: the recenter and Toggle VR buttons' request files and watcher (launcher/SessionControls.vb).
            Dim controls = SessionControls.Plan(context, settings, logFolder, options.LabRecenterAt, options.LabToggleVrAt)
            controls.Configure(start)
            ' Stop VR (SessionRequests): the DX12 renderer takes the request; the DX11 research proxy has no headset session to stop.
            Dim stopVr = If(options.Research, "", Path.Combine(logFolder, SessionRequests.StopVrFileName))
            If stopVr <> "" Then
                If File.Exists(stopVr) Then File.Delete(stopVr)
                start.Environment(SessionRequests.StopVrVariable) = stopVr
            Else
                start.Environment.Remove(SessionRequests.StopVrVariable)
            End If
            status.StopVrPath = stopVr
            Progress("Starting F1 2020…")
            WaitForGame(start, controls, (proxyName, proxyHash))
            If stopVr <> "" Then
                File.AppendAllLines(Path.Combine(logFolder, "session.txt"), {"stop_vr=" & If(File.Exists(stopVr), "requested", "")})
                If File.Exists(stopVr) Then File.Delete(stopVr)
            End If
            status.StopVrPath = ""
            Progress("Restoring original files…", "Restoring")
            If Not InstallContext.WaitUntilClosedAsync(InstallContext.CloseGrace).GetAwaiter().GetResult() Then
                Throw New IOException("F1 2020 is still running. Close it, then choose Restore original files.")
            End If
            Dim restored = Restore(context)
            If benchmark IsNot Nothing Then DirectStart.RemoveSessionResults(context, resultsBefore, startedUtc)
            Report("Ready", Ended("The VR session ended and the original files were restored." & If(restored = "", "", " " & restored)))
        Catch ex As Exception
            Dim message = ex.Message
            If Not InstallContext.GameRunning() Then
                Try
                    Progress("Restoring files after the error…", "Restoring")
                Catch
                    ' A progress write must not prevent recovery.
                End Try
                Try
                    Restore(context)
                Catch recovery As Exception
                    message &= Environment.NewLine & recovery.Message
                End Try
            Else
                message &= Environment.NewLine & "F1 2020 is still running. Close it, then choose Restore original files."
            End If
            Report("Failed", message, ex)
            Throw New IOException(message, ex)
        End Try
    End Sub

    ' The stock DX12 executable, windowed, optionally straight into the lab benchmark; the same journal and restore.
    ' Whether a normal Launch has game changes to apply, so it runs as a session (proxy placed, files restored after).
    ' Without any, Launch starts the game as before and changes nothing.
    Public Shared Function DesktopNeedsSession(settings As LauncherSettings, Optional driving As DrivingControls = Nothing) As Boolean
        Return settings.SkipIntroVideos OrElse settings.LaunchMode <> "normal" OrElse DesktopGraphics.Changed(settings) OrElse RumbleLaunch.Wanted(settings) OrElse
               (driving IsNot Nothing AndAlso driving.Applies AndAlso driving.NormalLaunch)
    End Function

    ' Controls > Driving for this session (SessionPresets.vb): in Practice and Race starts, and in Normal launches when
    ' chosen. A driving controls file that can't be read leaves F1 2020's presets as they are, as session.txt says.
    Private Function DrivingPresets(directStart As Boolean, logFolder As String) As SessionPresets
        Dim line As String
        Dim bindings = ""
        Dim result = SessionPresets.Empty()
        Try
            Dim controls = If(options.DrivingControlsFile <> "", DrivingControls.LoadFile(options.DrivingControlsFile), DrivingControls.Load(context))
            If Not controls.Applies Then
                line = "none"
            ElseIf Not directStart AndAlso Not controls.NormalLaunch Then
                line = "off in Normal launches"
            Else
                result = SessionPresets.Build(controls, ControllerPresets.Folder(context))
                line = result.Describe()
                ' Each binding as it went into the presets, so a session's log alone tells what an axis was bound as.
                Dim number = Function(value As Decimal) value.ToString("0.##", Globalization.CultureInfo.InvariantCulture)
                bindings = String.Join("; ", controls.Bindings.Select(Function(b) b.Device & ": " & b.Action & "=" & b.Input & " " & b.Calibration & " " &
                                                                         number(b.DeadZone) & "-" & number(b.Saturation)))
            End If
        Catch ex As IOException
            line = "not applied: " & ex.Message
            result = SessionPresets.Empty()
        End Try
        File.AppendAllLines(Path.Combine(logFolder, "session.txt"), {"driving_controls=" & line.Replace(Environment.NewLine, " "),
                                                                     "driving_bindings=" & bindings.Replace(vbCr, " ").Replace(vbLf, " "),
                                                                     "driving_wheels=" & result.Wheels})
        Return result
    End Function

    ' Normal Launch (ProJict 8f2c8569): DIRT3VR's desktop startup session. The DX12 proxy goes in for F12020VR's game
    ' changes only (no VR: F12020VR_ACTIVE stays unset): skipped intro logos and transition videos, Graphics > Desktop,
    ' the direct start, driving controls and controller rumble. Every file is journaled and restored as for Launch VR.
    Private Sub RunDesktop(files As SessionFiles, settings As LauncherSettings)
        status.LogFolder = CreateLogFolder()
        Dim payload = Package.ProxyPayload
        Dim blocked = RendererLoad.LaunchBlock(context, InstallContext.Dx12ExecutableName, Package.ProxyName(payload))
        If blocked <> "" Then Throw New IOException(blocked)
        Dim proxyHash = SafeFiles.Hash(Package.Verified(context, payload))
        File.WriteAllLines(Path.Combine(status.LogFolder, "session.txt"), {"launcher=" & BuildInfo.Version & " " & BuildInfo.Channel, "mode=desktop",
            "game=" & context.GameRoot, "proxy=" & payload & " " & proxyHash, "skip_videos=" & If(settings.SkipIntroVideos, "1", "0"),
            "research=" & String.Join(" ", options.ResearchEnvironment.Select(Function(p) p.Key & "=" & p.Value)),
            "benchmark=" & options.BenchmarkText(),
            "stop_after_s=" & If(options.StopAfter.HasValue, CInt(options.StopAfter.Value.TotalSeconds).ToString(), "")})
        Progress("Preparing game files…")
        ' The lab's benchmark, or the player's direct start (Launcher > Session), as for Launch VR.
        Dim direct = options.BenchmarkCamera = "" AndAlso settings.LaunchMode <> "normal"
        Dim benchmark = If(options.BenchmarkFile(), DirectStart.File(settings))
        Dim resultsBefore = DirectStart.ResultFiles(context)
        Dim startedUtc = DateTime.UtcNow
        ' Graphics > Desktop's choices for this session (journaled; the player's own come back when the game closes).
        ' Controls > Driving > Controller rumble, as for Launch VR.
        Dim telemetry = RumbleLaunch.Plan(RumbleLaunch.ReadGraphics(context), settings)
        File.AppendAllLines(Path.Combine(status.LogFolder, "session.txt"), {"desktop_graphics=" & DesktopGraphics.Describe(settings), "rumble=" & RumbleLaunch.Summary(settings, telemetry)})
        Dim presets = DrivingPresets(benchmark IsNot Nothing, status.LogFolder)
        files.Prepare(proxyHash, Package.ProxyHashes(context), SessionFiles.Merge(DesktopGraphics.Changes(settings).Concat(RumbleLaunch.SessionChanges(telemetry))), Sub() Worker.Invoke(context, "install-proxy", payload:=payload),
                      benchmark, Package.ProxyName(payload), presets)
        Dim start = Session.DesktopStartInfo(context)
        start.Environment.Remove("F12020VR_ACTIVE")
        If settings.SkipIntroVideos Then start.Environment("F12020VR_SKIP_MOVIES") = "1" Else start.Environment.Remove("F12020VR_SKIP_MOVIES")
        If options.Background Then start.Environment("F12020VR_LAB_BACKGROUND") = "1"
        start.Environment("F12020VR_DIAGNOSTICS") = If(settings.DiagnosticLogging OrElse options.Diagnostics, "1", "0")
        start.Environment("F12020VR_LOG_DIR") = status.LogFolder
        If benchmark IsNot Nothing Then start.ArgumentList.Add("-benchmark") : start.ArgumentList.Add(SessionFiles.LabFileName)
        If direct Then start.Environment("F12020VR_DIRECT_START") = "1" Else start.Environment.Remove("F12020VR_DIRECT_START")
        DirectAssists.Configure(start, settings, direct)
        RumbleLaunch.Configure(start, settings, telemetry)
        SessionPresets.Configure(start, presets)
        For Each pair In options.ResearchEnvironment
            start.Environment(pair.Key) = pair.Value
        Next
        Progress("Starting F1 2020…")
        WaitForGame(start, renderer:=(Package.ProxyName(payload), proxyHash))
        Progress("Restoring original files…", "Restoring")
        If Not InstallContext.WaitUntilClosedAsync(InstallContext.CloseGrace).GetAwaiter().GetResult() Then Throw New IOException("F1 2020 is still running. Close it, then choose Restore original files.")
        Restore(context)
        If benchmark IsNot Nothing Then DirectStart.RemoveSessionResults(context, resultsBefore, startedUtc)
        Report("Ready", Ended("F1 2020 closed and its original files were restored."))
    End Sub

    Private Sub RunStockDx12(files As SessionFiles, settings As LauncherSettings)
        Dim executable = Path.Combine(context.GameRoot, InstallContext.Dx12ExecutableName)
        SafeFiles.NoLinks(executable)
        If Not File.Exists(executable) OrElse SafeFiles.Hash(executable) <> InstallContext.Dx12Hash Then Throw New IOException("F1_2020_dx12.exe is missing or not the supported version.")
        If options.WindowWidth > 0 Then settings.VrWindowWidth = options.WindowWidth : settings.VrWindowHeight = options.WindowHeight
        status.LogFolder = CreateLogFolder()
        File.WriteAllLines(Path.Combine(status.LogFolder, "session.txt"), {"lab=stock-dx12", "game=" & context.GameRoot,
            "window=" & settings.VrWindowWidth & "x" & settings.VrWindowHeight, "benchmark=" & options.BenchmarkCamera & " " & options.BenchmarkTrack})
        Progress("Preparing game files…")
        Dim benchmark = options.BenchmarkFile()
        files.Prepare("", Package.ProxyHashes(context), SessionFiles.Merge(SessionFiles.VrDisplay(settings.VrWindowWidth, settings.VrWindowHeight).Concat(options.GraphicsChanges)), Sub()
                                                                                                                                                                            End Sub, benchmark)
        Dim start = Session.DesktopStartInfo(context)
        start.FileName = executable
        If benchmark IsNot Nothing Then start.ArgumentList.Add("-benchmark") : start.ArgumentList.Add(SessionFiles.LabFileName)
        Progress("Starting F1 2020 (DirectX 12)…")
        WaitForGame(start)
        Progress("Restoring original files…", "Restoring")
        If Not InstallContext.WaitUntilClosedAsync(InstallContext.CloseGrace).GetAwaiter().GetResult() Then Throw New IOException("F1 2020 is still running. Close it, then choose Restore original files.")
        Restore(context)
        Report("Ready", "The DX12 lab session ended and the original files were restored.")
    End Sub

    Private Function CreateLogFolder() As String
        Dim folder = Path.Combine(context.UserRoot, "logs", DateTime.Now.ToString("yyyyMMdd-HHmmss", Globalization.CultureInfo.InvariantCulture))
        Directory.CreateDirectory(folder)
        Return folder
    End Function

    ' Until every F1 2020 process has closed. The first rendered window is reported once; a lab run's time limit
    ' closes the game like its window's close button would, and ends it after 15 s if it doesn't close.
    ' controls: the session's controller watch, started with the game and stopped when it has closed.
    ' renderer: the proxy the session placed (file name and SHA-256), checked once the game window exists; Nothing for
    ' the stock lab session, which places none.
    Private Sub WaitForGame(start As ProcessStartInfo, Optional controls As SessionControls = Nothing, Optional renderer As (Name As String, Hash As String)? = Nothing)
        Using game = Process.Start(start), watch = controls
            If game Is Nothing Then Throw New IOException("F1 2020 could not start.")
            status.GameProcessId = game.Id
            controls?.Started(game.Id)
            Progress("Waiting for the F1 2020 window…", "Running")
            Dim started = Stopwatch.StartNew()
            Dim closeRequested As Stopwatch = Nothing
            Dim seen = False, labStopped = False
            Do
                Thread.Sleep(250)
                Dim running = InstallContext.GameRunning()
                seen = seen OrElse running
                controls?.Tick(started.Elapsed)
                If Not labStopped AndAlso options.LabStopVrAt.HasValue AndAlso status.StopVrPath <> "" AndAlso started.Elapsed >= options.LabStopVrAt.Value Then
                    labStopped = True
                    Dim line = "lab_stop_vr_utc=" & DateTime.UtcNow.ToString("o", Globalization.CultureInfo.InvariantCulture)
                    Try
                        SessionRequests.StopVr(status)
                    Catch ex As IOException
                        line = "lab_stop_vr=failed " & ex.Message
                    End Try
                    File.AppendAllLines(Path.Combine(status.LogFolder, "session.txt"), {line})
                End If
                If Not status.GameWindowReady AndAlso running Then
                    Dim window = GameWindow.Find(game.Id)
                    If window <> IntPtr.Zero Then
                        status.GameWindowReady = True : status.WindowClass = GameWindow.WindowClass(window)
                        ' Whether F1 2020 loaded F12020VR's proxy: antivirus, another mod's DLL or 'prefer system32 images'
                        ' leave it running flat (renderer-load.json in the session's logs).
                        If renderer.HasValue Then status.RendererMessage = If(RendererLoad.Diagnose(context, game.Id, status.LogFolder, renderer.Value.Name, renderer.Value.Hash).Message, "")
                        Progress(If(status.RendererMessage <> "", status.RendererMessage, "F1 2020 is running. The original files are restored when it closes."), "Running")
                    End If
                End If
                If Not running AndAlso (seen OrElse started.Elapsed > TimeSpan.FromSeconds(30)) Then Exit Do
                If options.StopAfter.HasValue AndAlso started.Elapsed >= options.StopAfter.Value Then
                    If closeRequested Is Nothing Then
                        Progress("Closing F1 2020 (lab time limit)…", "Running")
                        closeRequested = Stopwatch.StartNew()
                        CloseGame(False)
                    ElseIf closeRequested.Elapsed > TimeSpan.FromSeconds(15) Then
                        CloseGame(True)
                        closeRequested = Stopwatch.StartNew()
                    End If
                End If
            Loop
            If Not seen Then Throw New IOException("F1 2020 did not start. Check that Steam is running and that the game starts normally.")
            If Not status.GameWindowReady Then Throw New IOException("F1 2020 closed before its window opened. Open logs for details.")
        End Using
    End Sub

    Private Shared Sub CloseGame(kill As Boolean)
        For Each game In Process.GetProcessesByName("F1_2020").Concat(Process.GetProcessesByName("F1_2020_dx12"))
            Using game
                Try
                    If kill Then game.Kill(True) Else game.CloseMainWindow()
                Catch ex As Exception When TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is ComponentModel.Win32Exception
                    ' Already closing.
                End Try
            End Using
        Next
    End Sub
End Class
