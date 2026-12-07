Imports System.Drawing
Imports System.Windows.Forms

' Direct start (ProJict 59618b65, docs/research/direct-start.md): Practice or Race straight on the grid, with Launch and
' Launch VR, through F1 2020's own benchmark start (-benchmark <file>, docs/research/benchmark.md). The benchmark makes
' every car AI-driven; src/direct_start.cpp (F12020VR_DIRECT_START=1) keeps the followed car for the player. The
' benchmark file goes into <game>\benchmark for the session (journaled like the other changes), and the results and
' screenshots the benchmark writes are removed after the session. GRID Autosport VR's Launch mode, Practice and Race.
Public NotInheritable Class DirectStart
    Private Sub New()
    End Sub

    Public Shared ReadOnly Modes As String() = {"normal", "practice", "race"}
    ' The game's track folder names (2020_asset_groups\environment_package\tracks), in the 2020 calendar's order.
    Public Shared ReadOnly Tracks As (Id As String, Label As String)() = {
        ("melbourne", "Australia – Melbourne"), ("bahrain", "Bahrain – Sakhir"), ("hanoi", "Vietnam – Hanoi"), ("shanghai", "China – Shanghai"),
        ("zandvoort", "Netherlands – Zandvoort"), ("catalunya", "Spain – Catalunya"), ("monaco", "Monaco"), ("baku", "Azerbaijan – Baku"),
        ("montreal", "Canada – Montréal"), ("paul_ricard", "France – Paul Ricard"), ("austria", "Austria – Red Bull Ring"),
        ("silverstone", "Great Britain – Silverstone"), ("hungaroring", "Hungary – Hungaroring"), ("spa_francorchamps", "Belgium – Spa-Francorchamps"),
        ("monza", "Italy – Monza"), ("singapore", "Singapore – Marina Bay"), ("sochi", "Russia – Sochi"), ("suzuka", "Japan – Suzuka"),
        ("texas", "USA – Circuit of the Americas"), ("mexico", "Mexico – Mexico City"), ("brazil", "Brazil – Interlagos"), ("abu_dhabi", "Abu Dhabi – Yas Marina"),
        ("bahrain_pad", "Bahrain Short"), ("silverstone_int", "Great Britain Short"), ("texas_nat", "USA Short"), ("suzuka_east", "Japan Short")}
    ' F1 2020's weather names (the benchmark takes them as the game writes them).
    Public Shared ReadOnly Weathers As (Id As String, Label As String)() = {
        ("clear", "Clear"), ("light_cloud", "Light cloud"), ("overcast", "Overcast"), ("light_rain", "Light rain"), ("heavy_rain", "Heavy rain"), ("stormy", "Storm")}
    ' The 2020 grid: the car you drive is this driver's.
    Public Shared ReadOnly Drivers As (Id As String, Name As String, Team As String)() = {
        ("lewis_hamilton", "Lewis Hamilton", "Mercedes"), ("valtteri_bottas", "Valtteri Bottas", "Mercedes"),
        ("sebastian_vettel", "Sebastian Vettel", "Ferrari"), ("charles_leclerc", "Charles Leclerc", "Ferrari"),
        ("max_verstappen", "Max Verstappen", "Red Bull"), ("alexander_albon", "Alexander Albon", "Red Bull"),
        ("carlos_sainz", "Carlos Sainz", "McLaren"), ("lando_norris", "Lando Norris", "McLaren"),
        ("daniel_ricciardo", "Daniel Ricciardo", "Renault"), ("esteban_ocon", "Esteban Ocon", "Renault"),
        ("pierre_gasly", "Pierre Gasly", "AlphaTauri"), ("daniil_kvyat", "Daniil Kvyat", "AlphaTauri"),
        ("sergio_perez", "Sergio Pérez", "Racing Point"), ("lance_stroll", "Lance Stroll", "Racing Point"),
        ("kimi_raikkonen", "Kimi Räikkönen", "Alfa Romeo"), ("antonio_giovinazzi", "Antonio Giovinazzi", "Alfa Romeo"),
        ("romain_grosjean", "Romain Grosjean", "Haas"), ("kevin_magnussen", "Kevin Magnussen", "Haas"),
        ("george_russell", "George Russell", "Williams"), ("nicholas_latifi", "Nicholas Latifi", "Williams")}
    ' The benchmark's forced onboard cameras (VrSessionOptions.BenchmarkCameras, SessionFiles.BenchmarkCameraMode).
    Public Shared ReadOnly Cameras As (Id As String, Label As String)() = {("cockpit", "Cockpit"), ("pod", "T-cam"), ("nose", "Nose"), ("chase", "Chase"), ("chase_far", "Far chase")}
    Public Const MaximumOpponents As Integer = 19
    Public Const MaximumLaps As Integer = 50

    Public Shared Sub Validate(settings As LauncherSettings)
        If Not Modes.Contains(settings.LaunchMode) Then Throw New IOException("Choose Normal, Practice or Race as the launch mode.")
        If Not Tracks.Any(Function(t) t.Id = settings.DirectTrack) Then Throw New IOException("Choose one of the listed tracks.")
        If Not Weathers.Any(Function(w) w.Id = settings.DirectWeather) Then Throw New IOException("Choose one of the listed weathers.")
        If Not Drivers.Any(Function(d) d.Id = settings.DirectDriver) Then Throw New IOException("Choose one of the listed drivers.")
        If Not Cameras.Any(Function(c) c.Id = settings.DirectCamera) Then Throw New IOException("Choose one of the listed cameras.")
        If settings.DirectLaps < 1 OrElse settings.DirectLaps > MaximumLaps Then Throw New IOException("Choose 1 to " & MaximumLaps & " laps.")
        If settings.DirectOpponents < 1 OrElse settings.DirectOpponents > MaximumOpponents Then Throw New IOException("Choose 1 to " & MaximumOpponents & " opponents.")
        If settings.DirectGridSlot < 1 OrElse settings.DirectGridSlot > MaximumOpponents + 1 Then Throw New IOException("Choose a grid position from 1 to " & (MaximumOpponents + 1) & ".")
    End Sub

    ' The cars on the grid and the player's slot: Practice is the player alone; Race starts from the chosen slot, at
    ' most the last one.
    Public Shared Function Grid(settings As LauncherSettings) As (Cars As Integer, Slot As Integer)
        If settings.LaunchMode = "practice" Then Return (1, 1)
        Dim cars = Math.Clamp(settings.DirectOpponents, 1, MaximumOpponents) + 1
        Return (cars, Math.Clamp(settings.DirectGridSlot, 1, cars))
    End Function

    ' The benchmark file for a direct start, or Nothing for Normal.
    Public Shared Function File(settings As LauncherSettings) As Byte()
        If settings.LaunchMode = "normal" Then Return Nothing
        Dim grid = DirectStart.Grid(settings)
        Return SessionFiles.LabBenchmark(settings.DirectCamera, settings.DirectTrack, settings.DirectWeather, grid.Cars, settings.DirectLaps,
                                         True, settings.DirectDriver, grid.Slot, settings.DirectRepeat)
    End Function

    ' One line saying what Launch and Launch VR start ("" for Normal).
    Public Shared Function Describe(settings As LauncherSettings) As String
        If settings.LaunchMode = "normal" Then Return ""
        Dim track = Tracks.FirstOrDefault(Function(t) t.Id = settings.DirectTrack).Label
        Dim driver = Drivers.FirstOrDefault(Function(d) d.Id = settings.DirectDriver)
        Dim weather = Weathers.FirstOrDefault(Function(w) w.Id = settings.DirectWeather).Label
        Dim grid = DirectStart.Grid(settings)
        Dim laps = settings.DirectLaps & If(settings.DirectLaps = 1, " lap", " laps")
        Dim start = If(settings.LaunchMode = "practice", "Practice: " & driver.Name & "'s " & driver.Team & " at " & track & ", alone, ",
                       "Race: " & driver.Name & "'s " & driver.Team & " at " & track & ", from P" & grid.Slot & " of " & grid.Cars & ", ")
        Return start & laps & ", " & If(weather, "").ToLowerInvariant() & "."
    End Function

    ' The game's benchmark results folder (Documents\My Games\F1 2020\benchmark).
    Public Shared Function ResultsFolder(context As InstallContext) As String
        Return Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(context.GraphicsPath)), "benchmark")
    End Function

    ' The benchmark's own files there now, to leave alone after the session.
    Public Shared Function ResultFiles(context As InstallContext) As HashSet(Of String)
        Dim folder = ResultsFolder(context)
        If Not Directory.Exists(folder) Then Return New HashSet(Of String)(StringComparer.OrdinalIgnoreCase)
        Return New HashSet(Of String)(Directory.EnumerateFiles(folder, "Benchmark_*").Select(Function(f) Path.GetFileName(f)), StringComparer.OrdinalIgnoreCase)
    End Function

    ' After a session that started through the benchmark: the results, frame times and screenshots it wrote (files named
    ' as the benchmark names them, created since the session started and not there before) are removed. Returns how
    ' many.
    Public Shared Function RemoveSessionResults(context As InstallContext, before As HashSet(Of String), startedUtc As DateTime) As Integer
        Dim folder = ResultsFolder(context)
        If Not Directory.Exists(folder) Then Return 0
        SafeFiles.NoLinks(folder)
        Dim removed = 0
        For Each entry In Directory.EnumerateFiles(folder, "Benchmark_*").ToList()
            Dim name = Path.GetFileName(entry)
            If before.Contains(name) OrElse Not System.Text.RegularExpressions.Regex.IsMatch(name, "\ABenchmark_\d{4}-\d{2}-\d{2}_at_\d{2}-\d{2}-\d{2}(_frametimes\.csv|_start_screenshot\.bmp|_end_screenshot\.bmp|\.xml)\z") Then Continue For
            If IO.File.GetCreationTimeUtc(entry) < startedUtc.AddSeconds(-5) Then Continue For
            Try
                SafeFiles.NoLinks(entry)
                IO.File.Delete(entry) : removed += 1
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                ' Left in place; the next session leaves it too (it is then "before").
            End Try
        Next
        Return removed
    End Function
End Class

' Launcher > Session's launch mode (GRID Autosport VR's Session rows): Normal, Practice or Race, and for the last two the
' track, weather, driver, laps, opponents, grid position, camera and what happens after the finish.
Public NotInheritable Class DirectStartPicker
    Private ReadOnly mode As New ComboBox With {.Name = "LaunchMode", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly track As New ComboBox With {.Name = "DirectTrack", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly weather As New ComboBox With {.Name = "DirectWeather", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly driver As New ComboBox With {.Name = "DirectDriver", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly camera As New ComboBox With {.Name = "DirectCamera", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly afterFinish As New ComboBox With {.Name = "DirectAfterFinish", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly laps As New ValueSlider("DirectLaps", 1, DirectStart.MaximumLaps, 3, "")
    Private ReadOnly opponents As New ValueSlider("DirectOpponents", 1, DirectStart.MaximumOpponents, 19, "")
    Private ReadOnly gridSlot As New ValueSlider("DirectGridSlot", 1, DirectStart.MaximumOpponents + 1, 10, "")
    ' Raised when the launch mode or another choice changes (Launcher > Difficulty and assists follows the mode).
    Public Event Changed()

    Public ReadOnly Property ChosenMode As String
        Get
            Return DirectStart.Modes(Math.Max(0, mode.SelectedIndex))
        End Get
    End Property

    Private ReadOnly summary As New Label With {.Name = "DirectSummary", .AutoSize = True, .Tag = "hint", .UseMnemonic = False, .Margin = New Padding(0, 4, 0, 8)}

    Public ReadOnly Property ModeChoice As ComboBox
        Get
            Return mode
        End Get
    End Property

    Public Sub Build(section As Control, owner As Control)
        mode.Items.AddRange({"Normal: F1 2020's own menus", "Practice: on track alone", "Race: straight onto the grid"})
        For Each item In DirectStart.Tracks
            track.Items.Add(item.Label)
        Next
        For Each item In DirectStart.Weathers
            weather.Items.Add(item.Label)
        Next
        For Each item In DirectStart.Drivers
            driver.Items.Add(item.Name & " – " & item.Team)
        Next
        For Each item In DirectStart.Cameras
            camera.Items.Add(item.Label)
        Next
        afterFinish.Items.AddRange({"Quit to the desktop", "Start the same session again"})
        For Each box In {mode, track, weather, driver, camera, afterFinish}
            LauncherLayout.StyleChoice(box, owner)
        Next
        LauncherLayout.Field(section, "Launch mode", mode)
        LauncherLayout.Field(section, "Track", track)
        LauncherLayout.Field(section, "Weather", weather)
        LauncherLayout.Field(section, "Car", driver)
        LauncherLayout.Field(section, "Laps", laps)
        LauncherLayout.Field(section, "Opponents", opponents)
        LauncherLayout.Field(section, "Grid position", gridSlot)
        LauncherLayout.Field(section, "Camera", camera)
        LauncherLayout.Field(section, "After the finish", afterFinish)
        section.Controls.Add(summary)
        For Each box In {mode, track, weather, driver, camera, afterFinish}
            AddHandler box.SelectedIndexChanged, Sub() Refresh()
        Next
        For Each slider In {laps, opponents, gridSlot}
            AddHandler slider.ValueChanged, Sub() Refresh()
        Next
    End Sub

    Public Sub Show(settings As LauncherSettings)
        mode.SelectedIndex = Math.Max(0, Array.IndexOf(DirectStart.Modes, settings.LaunchMode))
        track.SelectedIndex = Math.Max(0, Array.FindIndex(DirectStart.Tracks, Function(t) t.Id = settings.DirectTrack))
        weather.SelectedIndex = Math.Max(0, Array.FindIndex(DirectStart.Weathers, Function(w) w.Id = settings.DirectWeather))
        driver.SelectedIndex = Math.Max(0, Array.FindIndex(DirectStart.Drivers, Function(d) d.Id = settings.DirectDriver))
        camera.SelectedIndex = Math.Max(0, Array.FindIndex(DirectStart.Cameras, Function(c) c.Id = settings.DirectCamera))
        afterFinish.SelectedIndex = If(settings.DirectRepeat, 1, 0)
        laps.Value = Math.Clamp(settings.DirectLaps, 1, DirectStart.MaximumLaps)
        opponents.Value = Math.Clamp(settings.DirectOpponents, 1, DirectStart.MaximumOpponents)
        gridSlot.Value = Math.Clamp(settings.DirectGridSlot, 1, DirectStart.MaximumOpponents + 1)
        Refresh()
    End Sub

    Public Sub Read(settings As LauncherSettings)
        settings.LaunchMode = DirectStart.Modes(Math.Max(0, mode.SelectedIndex))
        settings.DirectTrack = DirectStart.Tracks(Math.Max(0, track.SelectedIndex)).Id
        settings.DirectWeather = DirectStart.Weathers(Math.Max(0, weather.SelectedIndex)).Id
        settings.DirectDriver = DirectStart.Drivers(Math.Max(0, driver.SelectedIndex)).Id
        settings.DirectCamera = DirectStart.Cameras(Math.Max(0, camera.SelectedIndex)).Id
        settings.DirectRepeat = afterFinish.SelectedIndex = 1
        settings.DirectLaps = laps.Value : settings.DirectOpponents = opponents.Value : settings.DirectGridSlot = gridSlot.Value
    End Sub

    ' Rows that don't apply are greyed out; the summary says what the launch buttons start.
    Private Sub Refresh()
        Dim chosen = DirectStart.Modes(Math.Max(0, mode.SelectedIndex))
        Dim direct = chosen <> "normal"
        For Each item In New Control() {track, weather, driver, laps, camera, afterFinish}
            item.Enabled = direct
        Next
        opponents.Enabled = chosen = "race"
        gridSlot.Maximum = opponents.Value + 1
        gridSlot.Enabled = chosen = "race"
        Dim current As New LauncherSettings()
        Read(current)
        summary.Text = If(direct, DirectStart.Describe(current), "Launch and Launch VR open F1 2020's own menus, where you choose a mode and event.")
        RaiseEvent Changed()
    End Sub
End Class
