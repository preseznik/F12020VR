Imports System.Globalization
Imports System.Text.Json
Imports System.Text.Json.Serialization
Imports System.Text.RegularExpressions
Imports System.Windows.Forms

' One launcher binding: an F1 2020 action on one input of one device, with the calibrator settings F1 2020's action
' maps give each input (type, deadZone, saturation). Action, input and calibrator names are F1 2020's own, from its
' stock actionmaps\*.xml (docs/research/driving-controls.md). From DIRT3VR launcher/DrivingControls.vb (8b14acf),
' itself ported from GRID2VR's launcher/DrivingControls.cs.
Public NotInheritable Class DrivingBinding
    Public Property Action As String = ""
    ' DirectInput instance GUID, "xinput:0".."xinput:3" or "keyboard".
    Public Property DeviceId As String = ""
    ' The name shown: the DirectInput product name, "Xbox controller N" or "Keyboard".
    Public Property Device As String = ""
    ' What F1 2020's presets match as typeid: the DirectInput product GUID, "xinput_pad" or "keyboard".
    Public Property DeviceType As String = ""
    Public Property Input As String = ""
    Public Property Calibration As String = "uniDirectionalPositive"
    Public Property DeadZone As Decimal
    Public Property Saturation As Decimal = 1D

    <JsonIgnore>
    Public ReadOnly Property Keyboard As Boolean
        Get
            Return DeviceType = "keyboard"
        End Get
    End Property

    Public Function Copy() As DrivingBinding
        Return DirectCast(MemberwiseClone(), DrivingBinding)
    End Function

    Public Function SameAs(other As DrivingBinding) As Boolean
        Return other IsNot Nothing AndAlso Action = other.Action AndAlso DeviceId = other.DeviceId AndAlso Device = other.Device AndAlso DeviceType = other.DeviceType AndAlso
            Input = other.Input AndAlso Calibration = other.Calibration AndAlso DeadZone = other.DeadZone AndAlso Saturation = other.Saturation
    End Function
End Class

' A wheel's force feedback for a session: the <ForceFeedback> values of its F1 2020 preset (docs/research/
' driving-controls.md), which F1 2020's own Vibration & Force Feedback settings start from.
Public NotInheritable Class DrivingFeedback
    ' The wheel's DirectInput product GUID (its preset's typeid) and name.
    Public Property DeviceType As String = ""
    Public Property Device As String = ""
    Public Property Strength As Integer = 65
    Public Property OnTrack As Integer = 30
    Public Property Rumblestrip As Integer = 40
    Public Property OffTrack As Integer = 20
    ' F1 2020's Wheel Damper.
    Public Property WheelWeight As Integer = 5
    Public Property UndersteerEnhance As Boolean = True

    Public Const MaximumStrength As Integer = 150, MaximumEffect As Integer = 100

    Public Function Copy() As DrivingFeedback
        Return DirectCast(MemberwiseClone(), DrivingFeedback)
    End Function
End Class

Public NotInheritable Class DrivingWizardBatch
    Public ReadOnly Property Name As String
    Public ReadOnly Property Summary As String
    Public ReadOnly Property Actions As String()

    Public Sub New(name As String, summary As String, actions As String())
        Me.Name = name : Me.Summary = summary : Me.Actions = actions
    End Sub
End Class

' The player's launcher bindings and force feedback. Device identities are machine-specific, so they live in
' driving-controls.json beside the launcher settings, never in settings profiles; driving presets are separate files
' of the same format (Save / Load in the controls window).
Public NotInheritable Class DrivingControls
    Public Const MaxDevices As Integer = 16
    Public Const MaxFileBytes As Integer = 524288

    Public Property Version As Integer = 1
    Public Property Enabled As Boolean = True
    ' Also in Normal launches, not only in Practice and Race starts. A normal start loads the player's profile, and a
    ' control scheme they made in F1 2020's own Controls menu is theirs: the launcher only changes the presets.
    Public Property NormalLaunch As Boolean = True
    Public Property ListenAllDevices As Boolean = True
    Public Property Bindings As New List(Of DrivingBinding)
    Public Property Feedback As New List(Of DrivingFeedback)

    ' The actions the launcher binds, in the window's order: F1 2020's own names (its stock action maps hold 101; the
    ' rest are menu keys, debug and camera tools).
    Public Shared ReadOnly Actions As String() = {"Steer Left", "Steer Right", "Accelerate", "Brake", "Clutch", "Gear Up", "Gear Down",
        "DRS", "Pit Limiter", "Overtake", "MFD Button", "Pause", "Replay", "NextVehicleCamera", "Talk",
        "MFD Menu Up", "MFD Menu Down", "MFD Menu Left", "MFD Menu Right", "MFD Open Tab One", "MFD Open Tab Two", "MFD Open Tab Three", "MFD Open Tab Four", "MFD Open Tab Five",
        "Fuel Mix Up", "Fuel Mix Down", "Brake Bias Up", "Brake Bias Down", "Differential Up", "Differential Down", "ERS Mode Up", "ERS Mode Down",
        "Gear 1", "Gear 2", "Gear 3", "Gear 4", "Gear 5", "Gear 6", "Gear Reverse",
        "Look Left", "Look Right", "Look Up", "Look Down", "Look Back",
        "Menu Up", "Menu Down", "Menu Left", "Menu Right", "Menu Accept", "Menu Back", "Menu Start"}

    ' Actions F1 2020's presets bind to the same input as another (Menu Up and Menu DPad Up on the d-pad): a session
    ' writes the launcher's binding to both.
    Public Shared ReadOnly Twins As New Dictionary(Of String, String) From {
        {"Menu Up", "Menu DPad Up"}, {"Menu Down", "Menu DPad Down"}, {"Menu Left", "Menu DPad Left"}, {"Menu Right", "Menu DPad Right"}}

    ' What the window shows for F1 2020's less obvious action names.
    Private Shared ReadOnly Labels As New Dictionary(Of String, String) From {
        {"Overtake", "Overtake (ERS)"}, {"MFD Button", "MFD (multi-function display)"}, {"Replay", "Instant replay / flashback"},
        {"NextVehicleCamera", "Change camera"}, {"Talk", "Radio (voice commands)"}, {"MFD Menu Up", "MFD up"}, {"MFD Menu Down", "MFD down"},
        {"MFD Menu Left", "MFD left"}, {"MFD Menu Right", "MFD right"}, {"MFD Open Tab One", "MFD page 1"}, {"MFD Open Tab Two", "MFD page 2"},
        {"MFD Open Tab Three", "MFD page 3"}, {"MFD Open Tab Four", "MFD page 4"}, {"MFD Open Tab Five", "MFD page 5"}, {"Menu Accept", "Menu select"},
        {"Menu Start", "Menu start"}}

    Public Shared Function Label(action As String) As String
        Dim value As String = Nothing
        Return If(Labels.TryGetValue(action, value), value, action)
    End Function

    ' The wizard binds Essentials, then asks before each later batch. Together the batches cover every action once.
    Public Shared ReadOnly WizardBatches As DrivingWizardBatch() = {
        New DrivingWizardBatch("Essentials", "steering, pedals, gear up/down, DRS, pit limiter, overtake, MFD, pause, flashback and camera",
            {"Steer Left", "Steer Right", "Accelerate", "Brake", "Clutch", "Gear Up", "Gear Down", "DRS", "Pit Limiter", "Overtake", "MFD Button", "Pause", "Replay", "NextVehicleCamera"}),
        New DrivingWizardBatch("MFD and radio", "MFD up/down/left/right, its pages 1–5 and the radio",
            {"MFD Menu Up", "MFD Menu Down", "MFD Menu Left", "MFD Menu Right", "MFD Open Tab One", "MFD Open Tab Two", "MFD Open Tab Three", "MFD Open Tab Four", "MFD Open Tab Five", "Talk"}),
        New DrivingWizardBatch("Car settings", "fuel mix, brake bias, differential and ERS mode up/down (button boxes)",
            {"Fuel Mix Up", "Fuel Mix Down", "Brake Bias Up", "Brake Bias Down", "Differential Up", "Differential Down", "ERS Mode Up", "ERS Mode Down"}),
        New DrivingWizardBatch("H-pattern shifter", "Gear 1–6 and Reverse", {"Gear 1", "Gear 2", "Gear 3", "Gear 4", "Gear 5", "Gear 6", "Gear Reverse"}),
        New DrivingWizardBatch("Menu controls", "menu navigation, select, back and start",
            {"Menu Up", "Menu Down", "Menu Left", "Menu Right", "Menu Accept", "Menu Back", "Menu Start"}),
        New DrivingWizardBatch("Look around", "look left/right/up/down and back", {"Look Left", "Look Right", "Look Up", "Look Down", "Look Back"})}

    Public Shared ReadOnly Calibrations As String() = {"uniDirectionalPositive", "uniDirectionalNegative", "biDirectionalLower", "biDirectionalUpper"}

    ' The dead zone and saturation an axis bound to the action starts with: F1 2020's presets use 0% and 100% for
    ' steering and pedals.
    Public Shared Function DefaultCalibration(action As String) As (DeadZone As Decimal, Saturation As Decimal)
        Return (0D, 1D)
    End Function
    Public Shared ReadOnly XboxAxes As String() = {"xinput_left_stick_x", "xinput_left_stick_y", "xinput_right_stick_x", "xinput_right_stick_y", "xinput_left_trigger", "xinput_right_trigger"}
    Public Shared ReadOnly DirectAxes As String() = {"di_x_axis", "di_y_axis", "di_z_axis", "di_x_axis_rotation", "di_y_axis_rotation", "di_z_axis_rotation", "di_slider_0", "di_slider_1"}
    ' XInput wButtons bit order (DrivingInput.XboxButtonNames); bits 10 and 11 are unused.
    Public Shared ReadOnly XboxButtons As String() = {"xinput_dpad_up", "xinput_dpad_down", "xinput_dpad_left", "xinput_dpad_right", "xinput_button_start", "xinput_button_back",
        "xinput_button_left_stick", "xinput_button_right_stick", "xinput_button_left_shoulder", "xinput_button_right_shoulder", "", "", "xinput_button_a", "xinput_button_b", "xinput_button_x", "xinput_button_y"}

    Public Shared Function SettingsPath(context As InstallContext) As String
        Return Path.Combine(context.UserRoot, "driving-controls.json")
    End Function

    Public Shared Function PresetsPath(context As InstallContext) As String
        Return Path.Combine(context.UserRoot, "driving-presets")
    End Function

    Public Shared Function Load(context As InstallContext) As DrivingControls
        Dim file = SettingsPath(context)
        Return If(IO.File.Exists(file), LoadFile(file), New DrivingControls())
    End Function

    ' The saved driving controls, or Nothing when the file can't be read (the Controls tab says why).
    Public Shared Function TryLoad(context As InstallContext) As DrivingControls
        Try
            Return Load(context)
        Catch ex As IOException
            Return Nothing
        Catch ex As UnauthorizedAccessException
            Return Nothing
        End Try
    End Function

    Public Shared Function LoadFile(file As String) As DrivingControls
        SafeFiles.NoLinks(file)
        Dim bytes As Byte()
        Using stream = IO.File.OpenRead(file)
            If stream.Length < 1 OrElse stream.Length > MaxFileBytes Then Throw New IOException("The driving controls file is empty or too large.")
            bytes = New Byte(CInt(stream.Length) - 1) {}
            stream.ReadExactly(bytes)
            If stream.ReadByte() <> -1 Then Throw New IOException("The driving controls file changed while reading.")
        End Using
        If bytes.Length >= 3 AndAlso bytes(0) = &HEF AndAlso bytes(1) = &HBB AndAlso bytes(2) = &HBF Then bytes = bytes.Skip(3).ToArray()
        Dim value As DrivingControls
        Try
            value = JsonSerializer.Deserialize(Of DrivingControls)(bytes, SafeFiles.JsonOptions)
        Catch ex As JsonException
            Throw New IOException("The driving controls file is not valid JSON.", ex)
        End Try
        If value Is Nothing Then Throw New IOException("The driving controls file is invalid.")
        value.Validate()
        Return value
    End Function

    Public Sub Save(context As InstallContext)
        SaveFile(SettingsPath(context))
    End Sub

    Public Sub SaveFile(file As String)
        Validate()
        Dim found = Problems()
        If Enabled AndAlso found.Count > 0 Then Throw New IOException(String.Join(Environment.NewLine, found))
        Dim bytes = JsonSerializer.SerializeToUtf8Bytes(Copy(), SafeFiles.JsonOptions)
        If bytes.Length > MaxFileBytes Then Throw New IOException("The driving controls file is too large.")
        SafeFiles.WriteAtomic(Path.GetFullPath(file), bytes)
    End Sub

    Public Function Copy() As DrivingControls
        Return New DrivingControls With {.Enabled = Enabled, .NormalLaunch = NormalLaunch, .ListenAllDevices = ListenAllDevices,
            .Bindings = Bindings.Select(Function(b) b.Copy()).ToList(), .Feedback = Feedback.Select(Function(f) f.Copy()).ToList()}
    End Function

    Public Sub Validate()
        If Version <> 1 OrElse Bindings Is Nothing OrElse Feedback Is Nothing OrElse Bindings.Count > Actions.Length * MaxDevices OrElse Feedback.Count > MaxDevices Then Throw New IOException("The driving controls are invalid.")
        Dim slots As New HashSet(Of String)(StringComparer.OrdinalIgnoreCase)
        Dim families As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)
        For Each binding In Bindings
            If binding Is Nothing OrElse Not Actions.Contains(binding.Action) OrElse Not Calibrations.Contains(binding.Calibration) OrElse
                Not SafeName(binding.Device) OrElse String.IsNullOrWhiteSpace(binding.DeviceId) OrElse binding.DeviceId.Length > 128 OrElse binding.DeviceId.Any(Function(c) Char.IsControl(c)) OrElse
                binding.DeadZone < 0D OrElse binding.DeadZone > 0.9D OrElse binding.Saturation < 0.1D OrElse binding.Saturation > 1D OrElse binding.DeadZone >= binding.Saturation OrElse
                CSng(binding.DeadZone) >= CSng(binding.Saturation) OrElse Not ValidInput(binding) Then
                Throw New IOException("A driving binding is invalid. Check its device, input and calibration.")
            End If
            If Not slots.Add(binding.DeviceId & "/" & binding.Action) Then Throw New IOException("Two bindings for " & Label(binding.Action) & " on " & binding.Device & ".")
            Dim family As String = Nothing
            If families.TryGetValue(binding.DeviceId, family) AndAlso Not String.Equals(family, binding.DeviceType, StringComparison.OrdinalIgnoreCase) Then
                Throw New IOException("A device has conflicting controller types.")
            End If
            families(binding.DeviceId) = binding.DeviceType
        Next
        If families.Count > MaxDevices Then Throw New IOException("Driving controls support up to " & MaxDevices.ToString(CultureInfo.InvariantCulture) & " devices.")
        Dim wheels As New HashSet(Of String)(StringComparer.OrdinalIgnoreCase)
        For Each item In Feedback
            Dim parsed As Guid
            If item Is Nothing OrElse item.DeviceType Is Nothing OrElse item.DeviceType.Length <> 38 OrElse Not Guid.TryParseExact(item.DeviceType, "B", parsed) OrElse Not SafeName(item.Device) OrElse
                item.Strength < 0 OrElse item.Strength > DrivingFeedback.MaximumStrength OrElse
                {item.OnTrack, item.Rumblestrip, item.OffTrack, item.WheelWeight}.Any(Function(v) v < 0 OrElse v > DrivingFeedback.MaximumEffect) Then
                Throw New IOException("A wheel's force feedback settings are invalid.")
            End If
            If Not wheels.Add(item.DeviceType) Then Throw New IOException("Two force feedback settings for " & item.Device & ".")
        Next
    End Sub

    Private Shared Function SafeName(value As String) As Boolean
        Return Not String.IsNullOrWhiteSpace(value) AndAlso value.Length <= 260 AndAlso Not value.Any(Function(c) Char.IsControl(c))
    End Function

    Private Shared Function ValidInput(binding As DrivingBinding) As Boolean
        If binding.Input Is Nothing OrElse binding.DeviceType Is Nothing Then Return False
        If binding.Keyboard Then
            Dim code As Integer
            Return binding.DeviceId = "keyboard" AndAlso Regex.IsMatch(binding.Input, "\Avk_code_0x[0-9A-F]{2}\z") AndAlso
                Integer.TryParse(binding.Input.AsSpan(10), NumberStyles.HexNumber, CultureInfo.InvariantCulture, code) AndAlso code >= 8 AndAlso code <= 254
        End If
        If binding.DeviceType = "xinput_pad" Then
            Return Regex.IsMatch(binding.DeviceId, "\Axinput:[0-3]\z") AndAlso (XboxAxes.Contains(binding.Input) OrElse (binding.Input.Length > 0 AndAlso XboxButtons.Contains(binding.Input)))
        End If
        Dim parsed As Guid
        Return binding.DeviceType.Length = 38 AndAlso binding.DeviceId.Length = 38 AndAlso Guid.TryParseExact(binding.DeviceType, "B", parsed) AndAlso Guid.TryParseExact(binding.DeviceId, "B", parsed) AndAlso
            (DirectAxes.Contains(binding.Input) OrElse Regex.IsMatch(binding.Input, "\Adi_dpad_[0-3]_(up|down|left|right)\z") OrElse
             Regex.IsMatch(binding.Input, "\Adi_button_([0-9]|[1-9][0-9]|1[01][0-9]|12[0-7])\z"))
    End Function

    Public Function Problems() As List(Of String)
        Dim result As New List(Of String)
        For Each device In Bindings.GroupBy(Function(b) b.DeviceId, StringComparer.OrdinalIgnoreCase)
            Dim left = device.FirstOrDefault(Function(b) b.Action = "Steer Left")
            Dim right = device.FirstOrDefault(Function(b) b.Action = "Steer Right")
            If left IsNot Nothing AndAlso right IsNot Nothing AndAlso left.Input = right.Input AndAlso left.Calibration = right.Calibration Then
                result.Add("Steer Left and Steer Right on " & left.Device & " use the same direction. Bind steering again.")
            End If
        Next
        For Each binding In Bindings
            If binding.DeviceType = "xinput_pad" AndAlso binding.Input.EndsWith("_trigger", StringComparison.Ordinal) AndAlso binding.Calibration <> "uniDirectionalPositive" Then
                result.Add(Label(binding.Action) & ": Xbox triggers must increase when pressed.")
            End If
        Next
        Return result
    End Function

    ' Whether a session has anything here to apply.
    Public ReadOnly Property Applies As Boolean
        Get
            Return Enabled AndAlso (Bindings.Count > 0 OrElse Feedback.Count > 0)
        End Get
    End Property

    ' The devices with launcher bindings or force feedback: what F1 2020's presets match (typeid) and the name shown.
    Public Function Devices() As IReadOnlyList(Of (Type As String, Name As String))
        Return Bindings.Select(Function(b) (b.DeviceType, b.Device)).Concat(Feedback.Select(Function(f) (f.DeviceType, f.Device))).
            GroupBy(Function(d) d.Item1, StringComparer.OrdinalIgnoreCase).Select(Function(g) (g.Key, g.First().Item2)).ToArray()
    End Function

    ' The force feedback set for a wheel, or Nothing.
    Public Function FeedbackFor(deviceType As String) As DrivingFeedback
        Return Feedback.FirstOrDefault(Function(f) String.Equals(f.DeviceType, deviceType, StringComparison.OrdinalIgnoreCase))
    End Function

    ' One binding per action and device: replaces that device's binding for the action and keeps the action's bindings
    ' on other devices.
    Public Sub Assign(binding As DrivingBinding)
        Bindings.RemoveAll(Function(b) b.Action = binding.Action AndAlso String.Equals(b.DeviceId, binding.DeviceId, StringComparison.OrdinalIgnoreCase))
        Bindings.Add(binding)
    End Sub

    Public Sub SetFeedback(value As DrivingFeedback)
        Feedback.RemoveAll(Function(f) String.Equals(f.DeviceType, value.DeviceType, StringComparison.OrdinalIgnoreCase))
        Feedback.Add(value)
    End Sub

    ' A one-line summary for the Controls tab.
    Public Function Describe() As String
        If Bindings.Count = 0 AndAlso Feedback.Count = 0 Then Return "None yet: F1 2020's own preset for each device."
        Dim parts As New List(Of String)
        If Bindings.Count > 0 Then
            Dim actions = Bindings.Select(Function(b) b.Action).Distinct().Count()
            parts.Add(actions.ToString(CultureInfo.CurrentCulture) & If(actions = 1, " action", " actions") & " on " &
                      String.Join(", ", Bindings.Select(Function(b) b.Device).Distinct(StringComparer.OrdinalIgnoreCase)))
        End If
        If Feedback.Count > 0 Then parts.Add("force feedback for " & String.Join(", ", Feedback.Select(Function(f) f.Device)))
        Return String.Join("; ", parts) & "." & If(Enabled, "", " Off: sessions use F1 2020's presets.")
    End Function

    ' F1 2020's keyboard input name for a key (vk_code_0x26 = Up arrow), or Nothing.
    Public Shared Function KeyInput(key As Keys) As String
        Dim value = CInt(key And Keys.KeyCode)
        If value < 8 OrElse value > 254 OrElse key = Keys.LWin OrElse key = Keys.RWin OrElse key = Keys.Apps OrElse (key And Keys.Modifiers) <> 0 Then Return Nothing
        Return "vk_code_0x" & value.ToString("X2", CultureInfo.InvariantCulture)
    End Function
End Class

' Binding wizard progress, one batch at a time. Every batch after the first waits for Accept or Skip. Only finished
' batches are kept, so a skipped, cancelled or unfinished batch leaves that batch's current bindings untouched.
' From DIRT3VR launcher/DrivingControls.vb (8b14acf), unchanged.
Public NotInheritable Class DrivingWizard
    Private ReadOnly kept As New List(Of DrivingBinding)
    Private ReadOnly pending As New List(Of DrivingBinding)

    Public ReadOnly Property Batches As IReadOnlyList(Of DrivingWizardBatch)
    Public ReadOnly Property BatchIndex As Integer
    Public ReadOnly Property [Step] As Integer
    Public ReadOnly Property FinishedBatches As Integer
    Public ReadOnly Property Asking As Boolean
    Public ReadOnly Property Done As Boolean

    Public Sub New(batches As IReadOnlyList(Of DrivingWizardBatch))
        If batches Is Nothing OrElse batches.Count = 0 OrElse batches.Any(Function(b) b.Actions.Length = 0) Then Throw New ArgumentException("The binding wizard needs actions.", NameOf(batches))
        Me.Batches = batches
    End Sub

    Public ReadOnly Property Batch As DrivingWizardBatch
        Get
            Return Batches(_BatchIndex)
        End Get
    End Property

    Public ReadOnly Property Action As String
        Get
            Return If(_Asking OrElse _Done, Nothing, Batch.Actions(_Step))
        End Get
    End Property

    Public ReadOnly Property Bindings As IReadOnlyList(Of DrivingBinding)
        Get
            Return kept
        End Get
    End Property

    Public Sub Record(binding As DrivingBinding)
        Dim current = Action
        If current Is Nothing Then Throw New InvalidOperationException("The binding wizard is not capturing.")
        If binding IsNot Nothing AndAlso binding.Action <> current Then Throw New InvalidOperationException("The binding does not match the wizard step.")
        If binding IsNot Nothing Then pending.Add(binding)
        _Step += 1
        If _Step < Batch.Actions.Length Then Return
        kept.AddRange(pending) : pending.Clear() : _FinishedBatches += 1 : Advance()
    End Sub

    Public Sub Accept()
        If Not _Asking Then Throw New InvalidOperationException("The binding wizard is not asking.")
        _Asking = False
    End Sub

    Public Sub Skip()
        If Not _Asking Then Throw New InvalidOperationException("The binding wizard is not asking.")
        Advance()
    End Sub

    Public Sub Finish()
        pending.Clear() : _Asking = False : _Done = True
    End Sub

    Private Sub Advance()
        _Step = 0
        If _BatchIndex + 1 < Batches.Count Then
            _BatchIndex += 1 : _Asking = True
        Else
            _Asking = False : _Done = True
        End If
    End Sub
End Class
