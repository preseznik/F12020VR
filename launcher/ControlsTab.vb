Imports System.Drawing
Imports System.Windows.Forms

' The launcher's Controls tab (MainForm.BuildControls): the controls features of DIRT3VR, GRID2VR, DiRT2VR and
' GRIDAUTOSPORTVR that apply to F1 2020 (docs/research/controls.md):
' - Recenter: the key, a controller or wheel button (RecenterDevice.vb, SessionControls.vb), keep the horizon level;
'   the Toggle VR key and button (LauncherSettings.ToggleVrKey, ToggleVrDevice). From DIRT3VR's "VR and seat controls".
' - Seat and HUD menu: its fixed keys and Xbox buttons beside a wheel button for each action (wheel.txt,
'   SeatMenuWheel.vb), GRIDAUTOSPORTVR's panel controls table.
' - Driving controls: bindings, calibration and each wheel's force feedback (DrivingControlsForm.vb, from DIRT3VR),
'   which sessions write into F1 2020's own device presets (SessionPresets.vb, docs/research/driving-controls.md), so
'   players needn't use F1 2020's Controls menu. The window saves them itself (driving-controls.json).
' - Cockpit steering wheel: Default or Follow and the real wheel's rotation (GRIDAUTOSPORTVR's Controls > Driving >
'   Cockpit steering wheel; src/cockpit_wheel.h, docs/research/cockpit-wheel.md). Hide driver is not built yet.
' - Controller rumble: the strength of F1 2020's own Xbox controller rumble, and engine and braking rumble from its UDP
'   telemetry (DIRT3VR's Controls > General; RumbleLaunch, src/rumble.h).
' - Controllers: the Live input and force feedback window (DrivingInputMonitor.vb) with F1 2020's own presets.
' The other mods' force feedback shaping is not carried: F1 2020 drives force feedback itself.
' Everything else here is kept with Save settings or Launch VR, like the rest of the launcher.
Public NotInheritable Class ControlsTab
    Private ReadOnly owner As Form
    Private ReadOnly context As InstallContext
    Private ReadOnly notify As Action(Of String)
    Private ReadOnly tips As ToolTip
    Private ReadOnly recenterKeyButton As New Button With {.Name = "RecenterKey", .AutoSize = True}
    Private ReadOnly recenterNote As New TutorialNote("RecenterKeyNote", "", "")
    Private ReadOnly recenterDeviceButton As New Button With {.Name = "RecenterButton", .AutoSize = True, .UseMnemonic = False}
    Private ReadOnly clearRecenterDevice As New Button With {.Name = "ClearRecenterButton", .Text = "Clear", .AutoSize = True}
    Private ReadOnly keepLevel As New CheckBox With {.Name = "RecenterKeepLevel", .Text = "Keep the horizon level (recommended)", .AutoSize = True}
    Private ReadOnly toggleKeyButton As New Button With {.Name = "ToggleVrKey", .AutoSize = True}
    Private ReadOnly noToggleKey As New Button With {.Name = "NoToggleVrKey", .Text = "None", .AutoSize = True}
    Private ReadOnly toggleDeviceButton As New Button With {.Name = "ToggleVrButton", .AutoSize = True, .UseMnemonic = False}
    Private ReadOnly clearToggleDevice As New Button With {.Name = "ClearToggleVrButton", .Text = "Clear", .AutoSize = True}
    Private ReadOnly wheelButtons(SeatMenuWheel.Names.Length - 1) As Button
    Private ReadOnly wheelClear(SeatMenuWheel.Names.Length - 1) As Button
    Private ReadOnly liveInput As New Button With {.Name = "LiveInput", .Text = "Live input and force feedback…", .AutoSize = True}
    Private ReadOnly warnMissing As New CheckBox With {.Name = "WarnMissingControllers", .Text = "Warn at launch when a bound controller is not connected", .AutoSize = True}
    Private ReadOnly drivingButton As New Button With {.Name = "DrivingControls", .Text = "Driving controls…", .AutoSize = True}
    Private ReadOnly drivingSummary As New Label With {.Name = "DrivingControlsSummary", .AutoSize = True, .Margin = New Padding(0, 0, 0, 8), .UseMnemonic = False}
    ' Cockpit steering wheel: LauncherSettings.CockpitWheels in order; the rotation in steps of 10°.
    Private Shared ReadOnly CockpitWheelLabels As String() = {"Default (game)", "Follow"}
    Private ReadOnly cockpitWheel As New ComboBox With {.Name = "CockpitWheel", .AccessibleName = "Cockpit steering wheel", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private ReadOnly wheelRotation As New ValueSlider("WheelRotation", LauncherSettings.MinWheelRotation \ 10, LauncherSettings.MaxWheelRotation \ 10, 90,
                                                      valueLabels:=Enumerable.Range(LauncherSettings.MinWheelRotation \ 10, (LauncherSettings.MaxWheelRotation - LauncherSettings.MinWheelRotation) \ 10 + 1).Select(Function(tens) (tens * 10).ToString(Globalization.CultureInfo.InvariantCulture) & "°").ToArray())
    ' Controller rumble: 100-400% in 10% steps; engine and braking 0-100% in 5% steps, 0 shown as Off.
    Private ReadOnly rumbleStrength As New ValueSlider("RumbleStrength", 10, 40, LauncherSettings.DefaultRumbleStrength \ 10, valueLabels:=RumbleLabels(10, 40, 10, ""), recommendedValue:=LauncherSettings.DefaultRumbleStrength \ 10)
    Private ReadOnly rumbleEngine As New ValueSlider("RumbleEngine", 0, 20, LauncherSettings.DefaultRumbleEngine \ 5, valueLabels:=RumbleLabels(0, 20, 5, "Off"), recommendedValue:=LauncherSettings.DefaultRumbleEngine \ 5)
    Private ReadOnly rumbleBraking As New ValueSlider("RumbleBraking", 0, 20, LauncherSettings.DefaultRumbleBraking \ 5, valueLabels:=RumbleLabels(0, 20, 5, "Off"), recommendedValue:=LauncherSettings.DefaultRumbleBraking \ 5)
    Public Const RumbleHelp As String = "Makes F1 2020's own Xbox controller rumble stronger, since a controller feels little of it: 100% is the game's own, 300% by default, up to 400%. Weak rumble gets about that many times stronger, strong rumble eases towards full; the trigger rumble too. Turning vibration off in F1 2020 still turns the game's rumble off."
    Public Const RumbleEffectsHelp As String = "Engine and Braking add rumble F1 2020 doesn't have, made from its UDP telemetry: Engine hums with the revs and pulses at the rev limiter, Braking rumbles as you brake at speed, with a fast pulse when a wheel locks. Off turns either off (40% and 60% by default). Only a controller you drive with gets them: one F1 2020 rumbles, or whose buttons, sticks or triggers you used in the last 20 seconds. Sessions turn F1 2020's UDP telemetry on and keep it on this PC, and put your setting back after. If your own UDP telemetry is on (for SimHub, a dashboard or a motion rig) with format 2020, F12020VR reads it and still sends it on; with another format there is no engine or braking rumble, and your setting is left as it is. The session log says where the telemetry came from."
    Private ReadOnly names As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)
    Private recenterKey, recenterModifiers, toggleKey, toggleModifiers As Integer
    Private recenterDevice, toggleDevice As RecenterDeviceBinding
    ' The wheel buttons shown, and as wheel.txt holds them (Commit writes the difference).
    Private wheel, savedWheel As SeatMenuWheel
    ' "recenter" or "toggle" while a key button waits for a key.
    Private capturing As String = ""

    Public Sub New(owner As Form, context As InstallContext, settings As LauncherSettings, notify As Action(Of String), tips As ToolTip)
        Me.owner = owner : Me.context = context : Me.notify = notify : Me.tips = tips
        recenterKey = settings.RecenterKey : recenterModifiers = settings.RecenterModifiers
        toggleKey = settings.ToggleVrKey : toggleModifiers = settings.ToggleVrModifiers
        recenterDevice = settings.RecenterDevice : toggleDevice = settings.ToggleVrDevice
        keepLevel.Checked = settings.RecenterKeepLevel
        warnMissing.Checked = settings.WarnMissingControllers
        ShowCockpitWheel(settings)
        ShowRumble(settings)
        For Each item In If(settings.ControllerNames, New Dictionary(Of String, String)())
            names(item.Key) = item.Value
        Next
        LoadWheel()
    End Sub

    Private Sub LoadWheel()
        Try
            savedWheel = SeatMenuWheel.Load(context)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            savedWheel = New SeatMenuWheel()
            notify("The seat menu's wheel buttons could not be read: " & ex.Message)
        End Try
        wheel = savedWheel.Copy()
    End Sub

    Public Sub Build(body As Control)
        BuildRecenter(body)
        BuildSeatMenu(body)
        BuildControllers(body)
    End Sub

    Private Shared Function Note(name As String, brief As String, full As String) As Label
        Return New TutorialNote(name, brief, full)
    End Function

    Private Shared Function Row(name As String, ParamArray items As Control()) As FlowLayoutPanel
        Dim panel As New FlowLayoutPanel With {.Name = name, .AutoSize = True, .WrapContents = True, .Margin = New Padding(0)}
        panel.Controls.AddRange(items)
        Return panel
    End Function

    ' Recenter: the key, a controller or wheel button, the horizon; and the Toggle VR key and button.
    Public Sub BuildRecenter(body As Control)
        Dim section = LauncherLayout.Section(body, "VR shortcuts")
        LauncherLayout.Field(section, "Recenter key", Row("RecenterKeyRow", recenterKeyButton))
        section.Controls.Add(recenterNote)
        LauncherLayout.Field(section, "Controller / wheel button", Row("RecenterButtonRow", recenterDeviceButton, clearRecenterDevice))
        section.Controls.Add(Note("RecenterButtonNote", "", "Optional: a controller, wheel or button-box button (or D-pad / hat direction) that also recenters while F1 2020 is in front, so you can recenter without the keyboard. F12020VR reads the device without taking it over and sends nothing to the game; F1 2020 still receives the button, so pick one it doesn't use."))
        section.Controls.Add(keepLevel)
        section.Controls.Add(Note("RecenterKeepLevelNote", "", "On: recentering turns the view to face forward and keeps the horizon level, however your head is tilted. Off: the key or button also resets pitch and roll, so the way you hold your head when you press it becomes level; useful if your headset sits tilted."))
        LauncherLayout.Field(section, "Toggle VR key", Row("ToggleVrKeyRow", toggleKeyButton, noToggleKey))
        section.Controls.Add(Note("ToggleVrKeyNote", "Switches the headset between 3D and the virtual screen.", "In a 3D session this key switches the headset from 3D to the virtual screen, which shows F1 2020's own view, until you press it again: for a view that looks wrong or uncomfortable. F12 by default, as F1 2020 uses F1 to F11 itself; None turns it off."))
        LauncherLayout.Field(section, "Toggle VR button", Row("ToggleVrButtonRow", toggleDeviceButton, clearToggleDevice))
        section.Controls.Add(Note("ToggleVrButtonNote", "", "Optional: a controller, wheel or button-box button (or D-pad / hat direction) that does what the Toggle VR key does while F1 2020 is in front, so you can switch without the keyboard. As with the recenter button, F1 2020 still receives it: pick one it doesn't use."))
        AddHandler recenterKeyButton.Click, Sub() BeginKeyCapture("recenter")
        AddHandler toggleKeyButton.Click, Sub() BeginKeyCapture("toggle")
        For Each button In {recenterKeyButton, toggleKeyButton}
            AddHandler button.LostFocus, Sub()
                                             If capturing = "" Then Return
                                             capturing = "" : UpdateLabels()
                                         End Sub
        Next
        AddHandler noToggleKey.Click, Sub() ClearToggleKey()
        AddHandler recenterDeviceButton.Click, Sub()
                                                   Using dialog As New RecenterDeviceForm(DrivingInput.LibraryPath(context), accept:=AddressOf RecenterButtonProblem)
                                                       Dim chosen = dialog.ShowDialog(owner) = DialogResult.OK
                                                       Remember(dialog.Seen)
                                                       If chosen AndAlso dialog.Binding IsNot Nothing Then SetRecenterDevice(dialog.Binding)
                                                   End Using
                                               End Sub
        AddHandler clearRecenterDevice.Click, Sub() SetRecenterDevice(Nothing)
        AddHandler toggleDeviceButton.Click, Sub()
                                                 Using dialog As New RecenterDeviceForm(DrivingInput.LibraryPath(context), "Toggle VR button",
                                                                                        "Press the button, or the D-pad / hat direction, on your controller, wheel or button box that should switch between 3D and the virtual screen.",
                                                                                        AddressOf ToggleButtonProblem)
                                                     Dim chosen = dialog.ShowDialog(owner) = DialogResult.OK
                                                     Remember(dialog.Seen)
                                                     If chosen AndAlso dialog.Binding IsNot Nothing Then SetToggleDevice(dialog.Binding)
                                                 End Using
                                             End Sub
        AddHandler clearToggleDevice.Click, Sub() SetToggleDevice(Nothing)
        tips.SetToolTip(recenterKeyButton, "Click, then press the key or key combination that recenters the headset view while F1 2020 is in front.")
        tips.SetToolTip(toggleKeyButton, "Click, then press the key or key combination that switches between 3D and the virtual screen while F1 2020 is in front.")
        UpdateLabels()
    End Sub

    ' The seat and HUD menu: each action's fixed key and Xbox button, and its wheel button (wheel.txt).
    Public Sub BuildSeatMenu(body As Control)
        Dim section = LauncherLayout.Section(body, "Seat and HUD menu")
        section.Controls.Add(Note("SeatMenuControlsNote", "", "In 3D the seat and HUD menu (Seat & HUD tab) works with the keyboard key and Xbox controller button shown beside each action. A wheel or button box can work it too: bind a button to each action here, or in the headset on the menu's Wheel page. Bind one to Open, save and close, and you can open the menu without the keyboard. The wheel's first hat moves without a binding; PgUp / PgDn (LB / RB) and − / + (LT / RT) set the HUD's distance and size."))
        For i = 0 To SeatMenuWheel.Names.Length - 1
            Dim index = i
            ' The wheel button first; the fixed key and Xbox button after it, wrapping below on a narrow window.
            Dim fixedKeys As New Label With {.Name = "SeatMenuKeys" & i.ToString(Globalization.CultureInfo.InvariantCulture), .AutoSize = True, .UseMnemonic = False,
                                             .Text = "or " & SeatMenuWheel.KeyboardKeys(i) & " · " & SeatMenuWheel.XboxButtons(i), .Margin = New Padding(6, 9, 0, 0)}
            wheelButtons(i) = New Button With {.Name = "SeatMenuWheel" & i.ToString(Globalization.CultureInfo.InvariantCulture), .AutoSize = False, .Size = New Size(230, 32), .AutoEllipsis = True, .UseMnemonic = False, .TextAlign = ContentAlignment.MiddleLeft}
            wheelClear(i) = New Button With {.Name = "SeatMenuWheelClear" & i.ToString(Globalization.CultureInfo.InvariantCulture), .Text = "Clear", .AutoSize = True}
            LauncherLayout.Field(section, SeatMenuWheel.Labels(i), Row("SeatMenuRow" & i.ToString(Globalization.CultureInfo.InvariantCulture), wheelButtons(i), wheelClear(i), fixedKeys))
            AddHandler wheelButtons(i).Click, Sub() BindWheelButton(index)
            AddHandler wheelClear(i).Click, Sub() ClearWheelButton(index)
        Next
        section.Controls.Add(Note("SeatMenuWheelNote", "", "Wheel buttons are kept with Save settings or Launch VR and work from the next session; what you bind on the menu's Wheel page shows here after the session. The menu takes a button only while it is open, except Open, save and close; F1 2020 also receives it."))
        UpdateWheelLabels()
    End Sub

    ' Driving controls (the launcher's bindings and force feedback for sessions) and Controllers (the live input window).
    Public Sub BuildControllers(body As Control)
        Dim driving = LauncherLayout.Section(body, "Driving controls")
        LauncherLayout.Field(driving, "Bindings", Row("DrivingControlsRow", drivingButton))
        driving.Controls.Add(drivingSummary)
        driving.Controls.Add(Note("DrivingControlsNote", "Set up your wheel, pedals and controller here, not in F1 2020's menus.", "Bind keys, controller, wheel, pedal and shifter inputs, calibrate them and set each wheel's force feedback here instead of in F1 2020's menus. Sessions write them into F1 2020's own preset for each device and put the preset back after; actions you don't bind keep F1 2020's. Practice and Race starts always use them, Normal launches when you choose. The window saves them itself."))
        AddHandler drivingButton.Click, Sub()
                                            Using dialog As New DrivingControlsForm(context)
                                                dialog.ShowDialog(owner)
                                            End Using
                                            UpdateDrivingSummary()
                                        End Sub
        UpdateDrivingSummary()
        Dim wheelSection = LauncherLayout.Section(body, "Cockpit steering wheel")
        cockpitWheel.Items.AddRange(CockpitWheelLabels)
        LauncherLayout.StyleChoice(cockpitWheel, owner)
        LauncherLayout.Field(wheelSection, "Cockpit wheel", cockpitWheel)
        LauncherLayout.Field(wheelSection, "Your wheel's rotation", wheelRotation)
        wheelSection.Controls.Add(Note("CockpitWheelNote", "Follow turns the cockpit wheel with yours, up to 180° each way.", "F1 2020 turns the steering wheel in the cockpit 180° each way at full steering, whatever your wheel's rotation. Follow keeps the driver: the wheel and hands turn with yours, degree for degree, up to the game's 180°, and stay there as you turn further. Set Your wheel's rotation to the rotation in your wheel's driver software (G HUB, Fanatec, Thrustmaster), lock to lock, with F1 2020 using all of it (no steering saturation). Handling and force feedback are unchanged. VR sessions only."))
        tips.SetToolTip(cockpitWheel, "Default: F1 2020's own wheel, 180° each way at full steering. Follow: the cockpit wheel turns with yours up to 180° each way.")
        tips.SetToolTip(wheelRotation, "Your wheel's rotation lock to lock, as set in its driver software (900° is common). Used by Follow.")
        AddHandler cockpitWheel.SelectedIndexChanged, Sub() wheelRotation.Enabled = cockpitWheel.SelectedIndex > 0
        ShowCockpitWheel(Nothing)
        Dim rumble = LauncherLayout.Section(body, "Controller rumble")
        LauncherLayout.Field(rumble, "Strength", rumbleStrength)
        rumble.Controls.Add(Note("RumbleStrengthNote", "", RumbleHelp))
        LauncherLayout.Field(rumble, "Engine", rumbleEngine)
        LauncherLayout.Field(rumble, "Braking", rumbleBraking)
        rumble.Controls.Add(Note("RumbleEffectsNote", "", RumbleEffectsHelp))
        tips.SetToolTip(rumbleStrength, "Default: 300%. 100% is F1 2020's own rumble.")
        tips.SetToolTip(rumbleEngine, "Default: 40%. Hums with the revs on the light motor; Off turns it off.")
        tips.SetToolTip(rumbleBraking, "Default: 60%. Rumbles as you brake at speed, pulsing when a wheel locks; Off turns it off.")
        Dim section = LauncherLayout.Section(body, "Controllers")
        LauncherLayout.Field(section, "Live input", Row("LiveInputRow", liveInput))
        section.Controls.Add(Note("LiveInputNote", "", "Shows your wheel, pedals, shifter and controllers as Windows sees them, whether F1 2020 has a preset of its own for each, and tests rumble or force feedback. It changes nothing."))
        section.Controls.Add(warnMissing)
        section.Controls.Add(Note("WarnMissingControllersNote", "", "Before Launch and Launch VR, F12020VR looks for the wheels, pedals and button boxes your driving controls and buttons use. When Windows has given one a new identity (after a driver update or on another USB port), its bindings move to it by themselves. One that isn't connected is named before the game starts, so you can connect it first."))
        AddHandler liveInput.Click, Sub()
                                        Using monitor As New DrivingInputMonitor(DrivingInput.LibraryPath(context), ControllerPresets.Load(context))
                                            monitor.ShowDialog(owner)
                                            Remember(monitor.Seen)
                                        End Using
                                    End Sub
    End Sub

    Private Sub UpdateDrivingSummary()
        Dim saved = DrivingControls.TryLoad(context)
        drivingSummary.Text = If(saved Is Nothing, "The saved driving controls could not be read; sessions use F1 2020's presets.", saved.Describe())
    End Sub

    ' The cockpit wheel's mode and rotation from settings (Nothing: what the tab was created with, once its items exist).
    Private shownWheel As (Mode As String, Rotation As Integer) = ("game", 900)
    Private Sub ShowCockpitWheel(settings As LauncherSettings)
        If settings IsNot Nothing Then shownWheel = (settings.CockpitWheel, settings.WheelRotation)
        wheelRotation.Value = Math.Clamp(shownWheel.Rotation \ 10, LauncherSettings.MinWheelRotation \ 10, LauncherSettings.MaxWheelRotation \ 10)
        If cockpitWheel.Items.Count = 0 Then Return
        cockpitWheel.SelectedIndex = Math.Max(0, Array.IndexOf(LauncherSettings.CockpitWheels, shownWheel.Mode))
        wheelRotation.Enabled = cockpitWheel.SelectedIndex > 0
    End Sub

    Private Sub ShowRumble(settings As LauncherSettings)
        rumbleStrength.Value = Math.Clamp(settings.RumbleStrength \ 10, 10, 40)
        rumbleEngine.Value = Math.Clamp(settings.RumbleEngine \ 5, 0, 20)
        rumbleBraking.Value = Math.Clamp(settings.RumbleBraking \ 5, 0, 20)
    End Sub

    Private Shared Function RumbleLabels(low As Integer, high As Integer, stepPercent As Integer, zeroLabel As String) As String()
        Return Enumerable.Range(low, high - low + 1).Select(Function(value) If(value = 0 AndAlso zeroLabel <> "", zeroLabel, (value * stepPercent).ToString(Globalization.CultureInfo.CurrentCulture) & "%")).ToArray()
    End Function

    ' Device names for the wheel button labels.
    Private Sub Remember(seen As IReadOnlyDictionary(Of String, String))
        If seen Is Nothing OrElse seen.Count = 0 Then Return
        For Each item In seen
            names(item.Key) = item.Value
        Next
        UpdateWheelLabels()
    End Sub

    ' The launcher's settings from this tab (MainForm.ReadSettings).
    Public Sub Read(settings As LauncherSettings)
        settings.RecenterKey = recenterKey : settings.RecenterModifiers = recenterModifiers
        settings.ToggleVrKey = toggleKey : settings.ToggleVrModifiers = toggleModifiers
        settings.RecenterDevice = recenterDevice : settings.ToggleVrDevice = toggleDevice
        settings.RecenterKeepLevel = keepLevel.Checked
        settings.WarnMissingControllers = warnMissing.Checked
        settings.CockpitWheel = LauncherSettings.CockpitWheels(Math.Max(0, cockpitWheel.SelectedIndex))
        settings.WheelRotation = wheelRotation.Value * 10
        settings.RumbleStrength = rumbleStrength.Value * 10 : settings.RumbleEngine = rumbleEngine.Value * 5 : settings.RumbleBraking = rumbleBraking.Value * 5
        settings.RememberControllers(names)
    End Sub

    ' A whole set of settings (a loaded profile, the defaults) into the keys and buttons shown; nothing is saved.
    Public Sub Show(settings As LauncherSettings)
        recenterKey = settings.RecenterKey : recenterModifiers = settings.RecenterModifiers
        toggleKey = settings.ToggleVrKey : toggleModifiers = settings.ToggleVrModifiers
        recenterDevice = settings.RecenterDevice : toggleDevice = settings.ToggleVrDevice
        keepLevel.Checked = settings.RecenterKeepLevel
        warnMissing.Checked = settings.WarnMissingControllers
        ShowCockpitWheel(settings)
        ShowRumble(settings)
        UpdateLabels()
    End Sub

    ' After Save settings or Launch VR: writes the wheel buttons for the next session. Not while F1 2020 runs (the game
    ' saves its own copy when the player saves the menu). Returns what to add to the notice, or "".
    Public Function Commit() As String
        If wheel.SameAs(savedWheel) Then Return ""
        If GameBusy.Invoke() Then Return " The seat menu's wheel buttons were not saved while F1 2020 runs: save again after it closes."
        Try
            wheel.Save(context)
            savedWheel = wheel.Copy()
            Return ""
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            Return " The seat menu's wheel buttons could not be saved: " & ex.Message
        End Try
    End Function

    ' Whether a VR session or F1 2020 runs now; tests may replace it.
    Public Shared Property GameBusy As Func(Of Boolean) = Function() VrSession.Running() OrElse InstallContext.GameRunning()

    ' After a session: the wheel buttons the player saved on the menu's Wheel page. Unsaved changes here are kept.
    Public Sub Reload()
        Dim unsaved = Not wheel.SameAs(savedWheel)
        Dim pending = wheel
        LoadWheel()
        If unsaved Then wheel = pending
        UpdateWheelLabels()
    End Sub

    ' "recenter" or "toggle": the next key pressed sets it (public for the launcher tests).
    Public Sub BeginKeyCapture(which As String)
        capturing = which
        UpdateLabels()
        notify("Press the new " & If(which = "toggle", "Toggle VR", "recenter") & " key, with Ctrl, Alt or Shift if you like. Esc cancels.")
    End Sub

    ' One key press while a key button waits for a key (MainForm.ProcessCmdKey; public for the launcher tests).
    Public Function CaptureKey(keyData As Keys) As Boolean
        If capturing = "" Then Return False
        If RecenterShortcut.IsModifierOnly(keyData) Then Return True
        Dim which = capturing
        Dim title = If(which = "toggle", "Toggle VR", "Recenter")
        If keyData = Keys.Escape Then
            capturing = "" : UpdateLabels()
            notify(title & " key unchanged.")
            Return True
        End If
        Dim key = CInt(keyData And Keys.KeyCode), modifiers = RecenterShortcut.Modifiers(keyData)
        Dim problem = KeyProblem(which, key, modifiers)
        If problem <> "" Then
            notify(RecenterShortcut.Describe(key, modifiers) & " can't be used. " & problem & " Esc cancels.")
            Return True
        End If
        If which = "toggle" Then toggleKey = key : toggleModifiers = modifiers Else recenterKey = key : recenterModifiers = modifiers
        capturing = "" : UpdateLabels()
        Dim own = GameKey(key, modifiers)
        notify(title & " key set to " & RecenterShortcut.Describe(key, modifiers) & "." & If(own = "", "", " F1 2020 uses it too (" & own & ").") & " Save settings or Launch VR to keep it.")
        Return True
    End Function

    ' F1 2020's own keyboard action for a key alone, or "" (the game's actionmaps\keyboard.xml: F1 to F11).
    Private Shared ReadOnly GameFunctionKeys As String() = {"menu extra and MFD tab one", "menu extra and MFD tab two", "MFD tab three", "MFD tab four", "menu tab left and MFD tab five",
        "menu tab right", "menu trigger left", "menu trigger right", "menu right-stick click", "menu left-stick click", "its own head tracking reset"}

    Public Shared Function GameKey(key As Integer, modifiers As Integer) As String
        Return If(modifiers = 0 AndAlso key >= 112 AndAlso key <= 122, GameFunctionKeys(key - 112), "")
    End Function

    ' Why a key can't recenter or toggle VR, or "": Windows shortcuts, the other one's key and the seat menu's Tab.
    Private Function KeyProblem(which As String, key As Integer, modifiers As Integer) As String
        If Not RecenterShortcut.Valid(key, modifiers) Then Return "Choose another key; Windows shortcuts such as Alt+Tab are reserved."
        If key = 9 AndAlso modifiers = 0 Then Return "Tab opens the seat and HUD menu in 3D."
        If which = "toggle" Then Return LauncherSettings.ToggleVrKeyProblem(key, modifiers, recenterKey, recenterModifiers)
        If toggleKey <> 0 AndAlso key = toggleKey AndAlso modifiers = toggleModifiers Then Return RecenterShortcut.Describe(key, modifiers) & " toggles VR."
        Return ""
    End Function

    ' Public for the launcher tests: no Toggle VR key.
    Public Sub ClearToggleKey()
        toggleKey = 0 : toggleModifiers = 0
        If capturing = "toggle" Then capturing = ""
        UpdateLabels()
        notify("Toggle VR key removed: nothing switches the headset to the virtual screen during a session. Save settings or Launch VR to keep it.")
    End Sub

    ' Why a button can't recenter, or "" (RecenterDeviceForm's accept check).
    Public Function RecenterButtonProblem(binding As RecenterDeviceBinding) As String
        If toggleDevice IsNot Nothing AndAlso toggleDevice.SameInput(binding) Then Return binding.Control() & " on " & binding.DeviceName & " toggles VR."
        Return SeatMenuProblem(binding)
    End Function

    ' Why a button can't toggle VR, or "" (RecenterDeviceForm's accept check).
    Public Function ToggleButtonProblem(binding As RecenterDeviceBinding) As String
        If recenterDevice IsNot Nothing AndAlso recenterDevice.SameInput(binding) Then Return binding.Control() & " on " & binding.DeviceName & " recenters the view."
        Return SeatMenuProblem(binding)
    End Function

    ' Why a button can't recenter or toggle VR because the seat menu uses it, or "".
    Private Function SeatMenuProblem(binding As RecenterDeviceBinding) As String
        If binding.Xbox AndAlso binding.Input = "button:6" Then Return "The left-stick click opens the seat and HUD menu."
        Dim button = WheelButtonOf(binding)
        If button >= 0 Then
            Dim action = wheel.ActionOf(binding.DeviceId, button)
            If action >= 0 Then Return binding.Control() & " on " & binding.DeviceName & " works the seat menu (" & SeatMenuWheel.Labels(action) & ")."
        End If
        Return ""
    End Function

    ' Public for the launcher tests; the dialog sets it after a button press.
    Public Sub SetRecenterDevice(value As RecenterDeviceBinding)
        If value IsNot Nothing Then
            value.Validate()
            Dim problem = RecenterButtonProblem(value)
            If problem <> "" Then notify(problem & " Choose another button for recentering.") : Return
            If Not value.Xbox Then names(value.DeviceId) = value.DeviceName
        End If
        recenterDevice = value
        UpdateLabels()
        notify(If(value Is Nothing, "Controller / wheel recenter cleared.", "Recenter button set to " & value.Describe() & ".") & " Save settings or Launch VR to keep it.")
    End Sub

    ' The launch's controller check (ControllerCheck): the instance GUIDs of the recenter and Toggle VR buttons and the
    ' seat menu's wheel buttons as shown, and their move to a re-registered device. Returns what moved, for the notice.
    Public Function ButtonDevices(vr As Boolean) As IEnumerable(Of ControllerCheck.Device)
        If Not vr Then Return Array.Empty(Of ControllerCheck.Device)()
        Return ControllerCheck.Bound(recenterDevice).Concat(ControllerCheck.Bound(toggleDevice)).ToList()
    End Function

    Public Function WheelDeviceIds() As IEnumerable(Of String)
        Return wheel.DeviceIds()
    End Function

    Public Function Retarget(moves As IReadOnlyDictionary(Of String, ControllerCheck.Device)) As List(Of String)
        Dim moved As New List(Of String)
        Dim recentered = ControllerCheck.Apply(recenterDevice, moves)
        If recentered IsNot recenterDevice Then recenterDevice = recentered : moved.Add(recentered.DeviceName & " (recenter button)")
        Dim toggled = ControllerCheck.Apply(toggleDevice, moves)
        If toggled IsNot toggleDevice Then toggleDevice = toggled : moved.Add(toggled.DeviceName & " (Toggle VR button)")
        For Each item In moves
            If wheel.Retarget(item.Key, item.Value.Id) Then moved.Add(item.Value.Name & " (seat menu buttons)")
            If Not String.IsNullOrWhiteSpace(item.Value.Name) Then names(item.Value.Id) = item.Value.Name
        Next
        UpdateLabels() : UpdateWheelLabels()
        Return moved
    End Function

    Public Property WarnMissingControllers As Boolean
        Get
            Return warnMissing.Checked
        End Get
        Set(value As Boolean)
            warnMissing.Checked = value
        End Set
    End Property

    ' Public for the launcher tests; the dialog sets it after a button press.
    Public Sub SetToggleDevice(value As RecenterDeviceBinding)
        If value IsNot Nothing Then
            value.Validate("Toggle VR")
            Dim problem = ToggleButtonProblem(value)
            If problem <> "" Then notify(problem & " Choose another button for Toggle VR.") : Return
            If Not value.Xbox Then names(value.DeviceId) = value.DeviceName
        End If
        toggleDevice = value
        UpdateLabels()
        notify(If(value Is Nothing, "Toggle VR button cleared.", "Toggle VR button set to " & value.Describe() & ".") & " Save settings or Launch VR to keep it.")
    End Sub

    ' A DirectInput button's index, or -1 (an Xbox button or a hat direction).
    Private Shared Function WheelButtonOf(binding As RecenterDeviceBinding) As Integer
        If binding Is Nothing OrElse binding.Xbox OrElse Not binding.Input.StartsWith("button:", StringComparison.Ordinal) Then Return -1
        Return Integer.Parse(binding.Input.Substring(7), Globalization.CultureInfo.InvariantCulture)
    End Function

    ' Why a button can't work the seat menu, or "" (RecenterDeviceForm's accept check).
    Public Function WheelButtonProblem(binding As RecenterDeviceBinding) As String
        If binding.Xbox Then Return "An Xbox controller works the menu with its own buttons (beside each action); bind a wheel or button-box button here."
        Dim button = WheelButtonOf(binding)
        If button < 0 Then Return "The menu takes wheel buttons; a hat moves in the menu without a binding."
        If recenterDevice IsNot Nothing AndAlso recenterDevice.SameInput(binding) Then Return binding.Control() & " on " & binding.DeviceName & " recenters the view."
        If toggleDevice IsNot Nothing AndAlso toggleDevice.SameInput(binding) Then Return binding.Control() & " on " & binding.DeviceName & " toggles VR."
        If Not SeatMenuWheel.Valid(binding.DeviceId, button) Then Return "The menu can't use " & binding.Control() & "."
        Return ""
    End Function

    Private Sub BindWheelButton(index As Integer)
        Using dialog As New RecenterDeviceForm(DrivingInput.LibraryPath(context), "Seat menu: " & SeatMenuWheel.Labels(index),
                                               "Press the wheel or button-box button that should " & SeatMenuWheel.Labels(index).ToLowerInvariant() & " in the seat and HUD menu.",
                                               AddressOf WheelButtonProblem)
            Dim chosen = dialog.ShowDialog(owner) = DialogResult.OK
            Remember(dialog.Seen)
            If chosen AndAlso dialog.Binding IsNot Nothing Then SetWheelButton(index, dialog.Binding)
        End Using
    End Sub

    ' Public for the launcher tests; the dialog sets it after a button press. A button holds one action, as on the
    ' menu's Wheel page: it leaves the action it had.
    Public Sub SetWheelButton(index As Integer, value As RecenterDeviceBinding)
        Dim problem = WheelButtonProblem(value)
        If problem <> "" Then notify(problem) : Return
        Dim button = WheelButtonOf(value)
        Dim before = wheel.ActionOf(value.DeviceId, button)
        wheel.Assign(index, value.DeviceId, button)
        names(value.DeviceId) = value.DeviceName
        UpdateWheelLabels()
        notify(SeatMenuWheel.Labels(index) & ": " & wheel.Describe(index, names) & If(before >= 0 AndAlso before <> index, " (no longer " & SeatMenuWheel.Labels(before) & ")", "") & ". Save settings or Launch VR to keep it.")
    End Sub

    Public Sub ClearWheelButton(index As Integer)
        If Not wheel.Bound(index) Then Return
        wheel.Clear(index)
        UpdateWheelLabels()
        notify(SeatMenuWheel.Labels(index) & ": no wheel button. Save settings or Launch VR to keep it.")
    End Sub

    Private Sub UpdateLabels()
        recenterKeyButton.Text = If(capturing = "recenter", "Press a key…", RecenterShortcut.Describe(recenterKey, recenterModifiers))
        Dim own = GameKey(recenterKey, recenterModifiers)
        ' Brief: only a clash with one of F1 2020's own keys (Settings > Launcher preferences > Tutorial shows the rest).
        Dim clash = If(own = "" OrElse recenterKey = RecenterShortcut.DefaultKey, "",
                       "F1 2020 uses " & RecenterShortcut.Describe(recenterKey, recenterModifiers) & " too (" & own & "); another key, or Ctrl or Shift with it, avoids that.")
        recenterNote.SetTexts(clash, "Press " & RecenterShortcut.Describe(recenterKey, recenterModifiers) & " while F1 2020 is in front to recenter the view. " &
            If(own = "", "F1 2020 also receives the key; it uses F1 to F11 itself.",
               If(recenterKey = RecenterShortcut.DefaultKey, "It is F1 2020's own head tracking reset too, the same job.", clash)))
        recenterDeviceButton.Text = If(recenterDevice Is Nothing, "Bind a button…", recenterDevice.Describe())
        clearRecenterDevice.Enabled = recenterDevice IsNot Nothing
        toggleKeyButton.Text = If(capturing = "toggle", "Press a key…", If(toggleKey = 0, "None", RecenterShortcut.Describe(toggleKey, toggleModifiers)))
        noToggleKey.Enabled = toggleKey <> 0
        toggleDeviceButton.Text = If(toggleDevice Is Nothing, "Bind a button…", toggleDevice.Describe())
        clearToggleDevice.Enabled = toggleDevice IsNot Nothing
    End Sub

    Private Sub UpdateWheelLabels()
        For i = 0 To wheelButtons.Length - 1
            If wheelButtons(i) Is Nothing Then Continue For
            wheelButtons(i).Text = If(wheel.Bound(i), wheel.Describe(i, names), "Bind a wheel button…")
            wheelClear(i).Enabled = wheel.Bound(i)
            tips.SetToolTip(wheelButtons(i), If(wheel.Bound(i), wheel.Describe(i, names), "Click, then press the wheel or button-box button for " & SeatMenuWheel.Labels(i).ToLowerInvariant() & "."))
        Next
    End Sub

    ' For the launcher tests.
    Public ReadOnly Property RecenterKeyText As String
        Get
            Return recenterKeyButton.Text
        End Get
    End Property

    Public ReadOnly Property RecenterButtonText As String
        Get
            Return recenterDeviceButton.Text
        End Get
    End Property

    Public ReadOnly Property ToggleKeyText As String
        Get
            Return toggleKeyButton.Text
        End Get
    End Property

    Public ReadOnly Property ToggleButtonText As String
        Get
            Return toggleDeviceButton.Text
        End Get
    End Property

    Public Function WheelText(index As Integer) As String
        Return wheelButtons(index).Text
    End Function
End Class
