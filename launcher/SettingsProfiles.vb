Imports System.Text.Json
Imports System.Text.Json.Serialization

' Settings profiles and launcher defaults, from DIRT3VR launcher/SettingsProfiles.vb and LauncherDefaults.vb (8b14acf):
' named copies of the portable choices for this installation. Never machine paths, device bindings, the seat or HUD
' (they belong to the player's rig), game saves or detected XR data. docs/source-baseline.md.

' Portable choices only.
Public Class ProfileValues
    Public Property ModernInterface As Boolean = True
    Public Property Tutorial As Boolean
    Public Property RuntimeMode As String = "system"
    Public Property DiagnosticLogging As Boolean
    Public Property PerformanceDisplay As String = "off"
    Public Property SkipIntroVideos As Boolean = True
    Public Property VrStereo As Boolean = True
    Public Property Vr3dCarViews As Boolean = True
    Public Property Vr3dCinematic As Boolean = True
    Public Property VrSteadyCamera As Boolean = True
    ' The cockpit wheel's mode; the wheel's rotation belongs to the rig.
    Public Property CockpitWheel As String = "game"
    Public Property VrRenderScale As Integer = 100
    Public Property VrUpscale As Boolean
    Public Property VrFieldOfView As Integer = 100
    Public Property VrHelmetView As Boolean
    Public Property VrAntiAliasing As String = "cmaa2"
    Public Property VrDlssMode As String = "quality"
    Public Property VrDlssSharpness As Integer
    Public Property LighterReflections As Boolean
    Public Property SharedOncePerPair As Boolean
    Public Property FrameGeneration As Boolean
    Public Property VrGraphicsQuality As New Dictionary(Of String, String)
    Public Property VrWindowWidth As Integer = 1920
    Public Property VrWindowHeight As Integer = 1080
    Public Property VrScreenDistanceCm As Integer = 300
    Public Property VrScreenSize As Integer = 100
    Public Property RecenterKey As Integer = RecenterShortcut.DefaultKey
    Public Property RecenterModifiers As Integer
    Public Property RecenterKeepLevel As Boolean = True
    Public Property ToggleVrKey As Integer = LauncherSettings.DefaultToggleVrKey
    Public Property ToggleVrModifiers As Integer
    Public Property LaunchMode As String = "normal"
    Public Property DirectTrack As String = "melbourne"
    Public Property DirectWeather As String = "clear"
    Public Property DirectDriver As String = "sebastian_vettel"
    Public Property DirectLaps As Integer = 3
    Public Property DirectOpponents As Integer = 19
    Public Property DirectGridSlot As Integer = 10
    Public Property DirectCamera As String = "cockpit"
    Public Property DirectRepeat As Boolean
    Public Property DirectAiLevel As Integer = -1
    Public Property DirectGearbox As String = "game"
    Public Property DirectBrakingAssist As String = "game"
    Public Property DirectAbs As String = "game"
    Public Property DirectTractionControl As String = "game"
    Public Property DirectRacingLine As String = "game"
    Public Property DirectDamage As String = "game"
    Public Property DirectFlashbacks As String = "game"
    Public Property DesktopDisplayMode As String = "game"
    Public Property DesktopResolution As String = "game"
    Public Property DesktopVSync As String = "game"
    Public Property DesktopAntiAliasing As String = "game"
    Public Property DesktopGraphicsQuality As New Dictionary(Of String, String)

    Public Shared Function Capture(value As LauncherSettings) As ProfileValues
        value.Validate()
        Return New ProfileValues With {
            .ModernInterface = value.ModernInterface, .Tutorial = value.Tutorial, .RuntimeMode = value.RuntimeMode, .DiagnosticLogging = value.DiagnosticLogging, .PerformanceDisplay = value.PerformanceDisplay,
            .SkipIntroVideos = value.SkipIntroVideos, .VrStereo = value.VrStereo, .Vr3dCarViews = value.Vr3dCarViews, .Vr3dCinematic = value.Vr3dCinematic,
            .VrSteadyCamera = value.VrSteadyCamera, .CockpitWheel = value.CockpitWheel, .VrRenderScale = value.VrRenderScale, .VrUpscale = value.VrUpscale, .VrFieldOfView = value.VrFieldOfView, .VrHelmetView = value.VrHelmetView,
            .VrAntiAliasing = value.VrAntiAliasing, .VrDlssMode = value.VrDlssMode, .VrDlssSharpness = value.VrDlssSharpness, .LighterReflections = value.LighterReflections, .SharedOncePerPair = value.SharedOncePerPair, .FrameGeneration = value.FrameGeneration,
            .VrGraphicsQuality = New Dictionary(Of String, String)(value.VrGraphicsQuality),
            .VrWindowWidth = value.VrWindowWidth, .VrWindowHeight = value.VrWindowHeight, .VrScreenDistanceCm = value.VrScreenDistanceCm, .VrScreenSize = value.VrScreenSize,
            .RecenterKey = value.RecenterKey, .RecenterModifiers = value.RecenterModifiers, .RecenterKeepLevel = value.RecenterKeepLevel,
            .ToggleVrKey = value.ToggleVrKey, .ToggleVrModifiers = value.ToggleVrModifiers,
            .LaunchMode = value.LaunchMode, .DirectTrack = value.DirectTrack, .DirectWeather = value.DirectWeather, .DirectDriver = value.DirectDriver,
            .DirectLaps = value.DirectLaps, .DirectOpponents = value.DirectOpponents, .DirectGridSlot = value.DirectGridSlot, .DirectCamera = value.DirectCamera,
            .DirectRepeat = value.DirectRepeat,
            .DirectAiLevel = value.DirectAiLevel, .DirectGearbox = value.DirectGearbox, .DirectBrakingAssist = value.DirectBrakingAssist, .DirectAbs = value.DirectAbs,
            .DirectTractionControl = value.DirectTractionControl, .DirectRacingLine = value.DirectRacingLine, .DirectDamage = value.DirectDamage, .DirectFlashbacks = value.DirectFlashbacks,
            .DesktopDisplayMode = value.DesktopDisplayMode, .DesktopResolution = value.DesktopResolution, .DesktopVSync = value.DesktopVSync,
            .DesktopAntiAliasing = value.DesktopAntiAliasing, .DesktopGraphicsQuality = New Dictionary(Of String, String)(value.DesktopGraphicsQuality)}
    End Function

    ' This installation's settings with the profile's choices over them; everything else stays as it is here.
    Public Function ApplyTo(local As LauncherSettings) As LauncherSettings
        Dim result = LauncherDefaults.Copy(local)
        result.ModernInterface = ModernInterface : result.Tutorial = Tutorial : result.RuntimeMode = If(RuntimeMode, "system") : result.DiagnosticLogging = DiagnosticLogging : result.PerformanceDisplay = If(PerformanceDisplay, "off")
        result.SkipIntroVideos = SkipIntroVideos : result.VrStereo = VrStereo : result.Vr3dCarViews = Vr3dCarViews : result.Vr3dCinematic = Vr3dCinematic
        result.VrSteadyCamera = VrSteadyCamera : result.CockpitWheel = If(CockpitWheel, "game") : result.VrRenderScale = VrRenderScale : result.VrUpscale = VrUpscale : result.VrFieldOfView = VrFieldOfView : result.VrHelmetView = VrHelmetView
        result.VrAntiAliasing = If(VrAntiAliasing, "cmaa2") : result.VrDlssMode = If(LauncherSettings.VrDlssModes.Contains(VrDlssMode), VrDlssMode, "quality") : result.VrDlssSharpness = Math.Clamp((VrDlssSharpness \ 10) * 10, 0, 100) : result.LighterReflections = LighterReflections : result.SharedOncePerPair = SharedOncePerPair
        result.FrameGeneration = FrameGeneration
        result.VrGraphicsQuality = New Dictionary(Of String, String)(If(VrGraphicsQuality, New Dictionary(Of String, String)))
        result.VrWindowWidth = VrWindowWidth : result.VrWindowHeight = VrWindowHeight
        result.VrScreenDistanceCm = VrScreenDistanceCm : result.VrScreenSize = VrScreenSize
        result.RecenterKey = RecenterKey : result.RecenterModifiers = RecenterModifiers : result.RecenterKeepLevel = RecenterKeepLevel
        result.ToggleVrKey = ToggleVrKey : result.ToggleVrModifiers = ToggleVrModifiers
        result.LaunchMode = If(LaunchMode, "normal") : result.DirectTrack = If(DirectTrack, "melbourne") : result.DirectWeather = If(DirectWeather, "clear")
        result.DirectDriver = If(DirectDriver, "sebastian_vettel") : result.DirectLaps = DirectLaps : result.DirectOpponents = DirectOpponents
        result.DirectGridSlot = DirectGridSlot : result.DirectCamera = If(DirectCamera, "cockpit") : result.DirectRepeat = DirectRepeat
        result.DirectAiLevel = DirectAiLevel : result.DirectGearbox = If(DirectGearbox, "game") : result.DirectBrakingAssist = If(DirectBrakingAssist, "game")
        result.DirectAbs = If(DirectAbs, "game") : result.DirectTractionControl = If(DirectTractionControl, "game") : result.DirectRacingLine = If(DirectRacingLine, "game")
        result.DirectDamage = If(DirectDamage, "game") : result.DirectFlashbacks = If(DirectFlashbacks, "game")
        result.DesktopDisplayMode = If(DesktopDisplayMode, "game") : result.DesktopResolution = If(DesktopResolution, "game") : result.DesktopVSync = If(DesktopVSync, "game")
        result.DesktopAntiAliasing = If(DesktopAntiAliasing, "game")
        result.DesktopGraphicsQuality = New Dictionary(Of String, String)(If(DesktopGraphicsQuality, New Dictionary(Of String, String)))
        result.Validate()
        Return result
    End Function
End Class

Public NotInheritable Class LauncherDefaults
    Private Sub New()
    End Sub

    ' A deep copy (the settings file's own serialization).
    Public Shared Function Copy(value As LauncherSettings) As LauncherSettings
        Return JsonSerializer.Deserialize(Of LauncherSettings)(JsonSerializer.Serialize(value))
    End Function

    ' Every launcher choice back to its default, except what belongs to this PC: where the VR runtimes are installed,
    ' the names of controllers seen, and the seat and the wheel's rotation (the player's rig).
    Public Shared Function All(current As LauncherSettings) As LauncherSettings
        Dim result As New LauncherSettings With {
            .SteamRuntimeManifest = current.SteamRuntimeManifest, .OtherRuntimeManifest = current.OtherRuntimeManifest,
            .VdxrRuntimeManifest = current.VdxrRuntimeManifest,
            .SeatRightMm = current.SeatRightMm, .SeatUpMm = current.SeatUpMm, .SeatForwardMm = current.SeatForwardMm, .WheelRotation = current.WheelRotation}
        For Each item In If(current.ControllerNames, New Dictionary(Of String, String)())
            result.ControllerNames(item.Key) = item.Value
        Next
        Return result
    End Function
End Class

Public Class SettingsProfile
    Public Const CurrentSchema As Integer = 1
    Public Const KindName As String = "F12020VR.SettingsProfile"
    Public Property Kind As String
    Public Property Schema As Integer
    Public Property Name As String
    Public Property Settings As ProfileValues

    Public Sub Validate()
        If Kind <> KindName OrElse Schema < 1 OrElse Schema > CurrentSchema Then Throw New IOException("This is not a supported F12020VR settings profile.")
        Name = SettingsProfileStore.ValidateName(Name)
        If Settings Is Nothing Then Throw New IOException("The profile has no settings.")
        Settings.ApplyTo(New LauncherSettings())
    End Sub
End Class

Public Class SettingsProfileEntry
    Public Property Id As String
    Public Property Profile As SettingsProfile
    Public Property Revision As String
    Public Property Problem As String
    Public Overrides Function ToString() As String
        Return If(Profile?.Name, "Unavailable profile (" & Id.Substring(0, 8) & ")")
    End Function
End Class

Public Class SettingsProfileStore
    Private Const MaximumBytes As Integer = 65536
    Private Const MaximumProfiles As Integer = 128
    Private Shared ReadOnly Options As New JsonSerializerOptions With {
        .WriteIndented = True, .PropertyNameCaseInsensitive = True,
        .UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow, .MaxDepth = 8}
    Public ReadOnly Folder As String

    Public Sub New(context As InstallContext)
        Folder = Path.Combine(context.UserRoot, "settings-profiles")
    End Sub

    Public Shared Function ValidateName(value As String) As String
        If value Is Nothing Then Throw New IOException("Enter a profile name.")
        value = value.Trim().Normalize()
        If value.Length = 0 OrElse value.Length > 64 OrElse value.Any(Function(c) Char.IsControl(c)) Then
            Throw New IOException("Use a profile name of 1–64 characters without control characters.")
        End If
        Return value
    End Function

    Private Function ProfilePath(id As String) As String
        Dim parsed As Guid
        If Not Guid.TryParseExact(id, "N", parsed) Then Throw New IOException("Invalid settings profile identifier.")
        Return Path.Combine(Folder, parsed.ToString("N") & ".json")
    End Function

    Private Shared Function ReadBytes(filename As String) As Byte()
        SafeFiles.NoLinks(filename)
        Using stream As New FileStream(filename, FileMode.Open, FileAccess.Read, FileShare.Read)
            If stream.Length > MaximumBytes Then Throw New IOException("The settings profile exceeds 64 KiB.")
            Dim bytes(CInt(stream.Length) - 1) As Byte
            stream.ReadExactly(bytes)
            Return bytes
        End Using
    End Function

    Private Shared Sub CheckDuplicateKeys(element As JsonElement)
        If element.ValueKind <> JsonValueKind.Object Then Return
        Dim names As New HashSet(Of String)(StringComparer.OrdinalIgnoreCase)
        For Each item In element.EnumerateObject()
            If Not names.Add(item.Name) Then Throw New IOException("The profile contains a duplicate field: " & item.Name)
            CheckDuplicateKeys(item.Value)
        Next
    End Sub

    Private Shared Function Decode(bytes As Byte()) As SettingsProfile
        If bytes.Length >= 3 AndAlso bytes(0) = &HEF AndAlso bytes(1) = &HBB AndAlso bytes(2) = &HBF Then bytes = bytes.Skip(3).ToArray()
        Using document = JsonDocument.Parse(bytes, New JsonDocumentOptions With {.MaxDepth = 8})
            CheckDuplicateKeys(document.RootElement)
        End Using
        Dim profile = JsonSerializer.Deserialize(Of SettingsProfile)(bytes, Options)
        If profile Is Nothing Then Throw New IOException("The settings profile is empty.")
        profile.Validate()
        Return profile
    End Function

    Public Function Read(id As String) As SettingsProfileEntry
        Dim bytes = ReadBytes(ProfilePath(id))
        Return New SettingsProfileEntry With {.Id = id, .Profile = Decode(bytes), .Revision = SafeFiles.HashBytes(bytes)}
    End Function

    Public Function List() As List(Of SettingsProfileEntry)
        SafeFiles.NoLinks(Folder)
        Dim result As New List(Of SettingsProfileEntry)
        If Not Directory.Exists(Folder) Then Return result
        Dim files = Directory.EnumerateFiles(Folder, "*.json").Where(
            Function(filename) System.Text.RegularExpressions.Regex.IsMatch(Path.GetFileNameWithoutExtension(filename), "\A[0-9a-fA-F]{32}\z"))
        For Each filename In files.Take(MaximumProfiles + 1)
            If result.Count >= MaximumProfiles Then Throw New IOException("Too many settings profiles. Keep at most 128 in this installation.")
            Dim id = Path.GetFileNameWithoutExtension(filename), parsed As Guid
            If Not Guid.TryParseExact(id, "N", parsed) Then Continue For
            Try
                result.Add(Read(id))
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is JsonException OrElse TypeOf ex Is UnauthorizedAccessException
                result.Add(New SettingsProfileEntry With {.Id = id, .Problem = ex.Message})
            End Try
        Next
        Return result.OrderBy(Function(entry) entry.ToString(), StringComparer.OrdinalIgnoreCase).ToList()
    End Function

    Private Function MakeProfile(name As String, values As ProfileValues, Optional exceptId As String = Nothing) As SettingsProfile
        Dim profile As New SettingsProfile With {.Kind = SettingsProfile.KindName, .Schema = SettingsProfile.CurrentSchema, .Name = name, .Settings = values}
        profile.Validate()
        Dim entries = List()
        If exceptId Is Nothing AndAlso entries.Count >= MaximumProfiles Then Throw New IOException("Keep at most 128 settings profiles per installation.")
        If entries.Any(Function(entry) entry.Id <> exceptId AndAlso String.Equals(entry.Profile?.Name, profile.Name, StringComparison.OrdinalIgnoreCase)) Then
            Throw New IOException("A settings profile with that name already exists. Choose another name or update the selected profile.")
        End If
        Return profile
    End Function

    Public Function Create(name As String, values As ProfileValues) As SettingsProfileEntry
        Dim profile = MakeProfile(name, values), id = Guid.NewGuid().ToString("N")
        SafeFiles.WriteAtomic(ProfilePath(id), JsonSerializer.SerializeToUtf8Bytes(profile, Options))
        Return Read(id)
    End Function

    Private Sub RequireUnchanged(entry As SettingsProfileEntry)
        If entry Is Nothing OrElse String.IsNullOrEmpty(entry.Revision) OrElse SafeFiles.HashBytes(ReadBytes(ProfilePath(entry.Id))) <> entry.Revision Then
            Throw New IOException("The selected profile changed or is unavailable. Refresh the list before trying again.")
        End If
    End Sub

    Public Function Update(entry As SettingsProfileEntry, name As String, values As ProfileValues) As SettingsProfileEntry
        RequireUnchanged(entry)
        Dim profile = MakeProfile(name, values, entry.Id)
        SafeFiles.WriteAtomic(ProfilePath(entry.Id), JsonSerializer.SerializeToUtf8Bytes(profile, Options))
        Return Read(entry.Id)
    End Function

    Public Sub Delete(entry As SettingsProfileEntry)
        RequireUnchanged(entry)
        File.Delete(ProfilePath(entry.Id))
    End Sub

    Public Function Import(filename As String) As SettingsProfileEntry
        Dim profile = Decode(ReadBytes(filename))
        Dim name = profile.Name, suffix = 2
        Dim names = List().Where(Function(entry) entry.Profile IsNot Nothing).Select(Function(entry) entry.Profile.Name).ToHashSet(StringComparer.OrdinalIgnoreCase)
        Do While names.Contains(name)
            Dim ending = " (" & suffix.ToString() & ")"
            name = profile.Name.Substring(0, Math.Min(profile.Name.Length, 64 - ending.Length)) & ending
            suffix += 1
        Loop
        Return Create(name, profile.Settings)
    End Function

    Public Sub Export(entry As SettingsProfileEntry, filename As String)
        RequireUnchanged(entry)
        Dim destination = Path.GetFullPath(filename)
        Dim storeRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(Folder)) & Path.DirectorySeparatorChar
        If destination.StartsWith(storeRoot, StringComparison.OrdinalIgnoreCase) Then Throw New IOException("Export outside the internal settings-profiles folder.")
        SafeFiles.WriteAtomic(destination, JsonSerializer.SerializeToUtf8Bytes(Read(entry.Id).Profile, Options))
    End Sub
End Class
