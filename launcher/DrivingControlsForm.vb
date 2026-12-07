Imports System.Globalization
Imports System.Drawing
Imports System.Runtime.InteropServices
Imports System.Windows.Forms

' Controls > Driving's window: the binding wizard, single-action rebinding, calibration, each wheel's force feedback and
' saved driving presets, for sessions to write into F1 2020's own device presets (SessionPresets.vb). From DIRT3VR
' launcher/DrivingControlsForm.vb (8b14acf), itself ported from GRID2VR's launcher/DrivingControlsForm.cs; F12020VR adds
' the force feedback window (F1 2020's preset values) and leaves out DiRT 3's gearbox, device choice and wheel rotation.
Public NotInheritable Class DrivingControlsForm
    Inherits LauncherForm

    Public Const RuntimeNotice As String = "Keyboard, controller, wheel, pedals and shifter work together, one binding per action on each device. F1 2020 starts with these in its own preset for each device; actions without a launcher binding keep the preset's."

    Private ReadOnly context As InstallContext
    Private ReadOnly libraryPath As String
    Private ReadOnly presets As ControllerPresets
    Private model As DrivingControls
    Private ReadOnly enabledBox As New CheckBox With {.Name = "DrivingEnabled", .Text = "Use launcher driving controls", .AutoSize = True}
    Private ReadOnly normalBox As New CheckBox With {.Name = "DrivingNormalLaunch", .Text = "Also in Normal launches", .AutoSize = True, .Margin = New Padding(24, 3, 3, 3)}
    Private ReadOnly rows As New ListView With {.Name = "DrivingRows", .View = View.Details, .FullRowSelect = True, .MultiSelect = False, .Dock = DockStyle.Fill, .HideSelection = False, .ShowItemToolTips = True}
    Private ReadOnly presetNote As New Label With {.Name = "DrivingPresetNote", .AutoSize = True, .MaximumSize = New Size(900, 0), .Margin = New Padding(0, 8, 0, 0), .UseMnemonic = False}
    Private ReadOnly bindKeyboard As Button
    Private ReadOnly bindDevice As Button
    Private ReadOnly calibrateButton As Button
    Private ReadOnly removeButton As Button
    Private ReadOnly resetButton As Button
    ' Live highlight: bound rows light up while their input is pressed or moved.
    Private ReadOnly pollTimer As New Timer With {.Interval = 50}
    Private ReadOnly rests As New Dictionary(Of String, DrivingInput.Sample)(StringComparer.OrdinalIgnoreCase)
    Private input As DrivingInput

    <DllImport("user32.dll")> Private Shared Function GetAsyncKeyState(key As Integer) As Short
    End Function

    Public Sub New(context As InstallContext, Optional libraryPath As String = Nothing, Optional controllerPresets As ControllerPresets = Nothing)
        Me.context = context
        Me.libraryPath = If(libraryPath, DrivingInput.LibraryPath(context))
        presets = If(controllerPresets, ControllerPresets.Load(context))
        Dim loadProblem As String = Nothing
        Try
            model = DrivingControls.Load(context)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            model = New DrivingControls()
            loadProblem = "The saved driving controls could not be read: " & ex.Message & Environment.NewLine & Environment.NewLine & "This window starts empty; Save replaces them."
        End Try
        Text = "F12020VR — Driving controls" : ClientSize = New Size(980, 700) : MinimumSize = New Size(760, 560)
        StartPosition = FormStartPosition.CenterParent : AutoScaleMode = AutoScaleMode.Dpi
        enabledBox.Checked = model.Enabled
        normalBox.Checked = model.NormalLaunch : normalBox.Enabled = enabledBox.Checked
        AddHandler enabledBox.CheckedChanged, Sub() normalBox.Enabled = enabledBox.Checked
        rows.Columns.Add("Action", 210) : rows.Columns.Add("Device", 280) : rows.Columns.Add("Input", 200)
        rows.Columns.Add("Dead zone", 100) : rows.Columns.Add("Saturation", 110)
        ' Drawn here so a lit row shows the accent even while selected.
        rows.OwnerDraw = True
        AddHandler rows.DrawColumnHeader, Sub(sender, e) e.DrawDefault = True
        AddHandler rows.DrawItem, Sub(sender, e) e.DrawDefault = False
        AddHandler rows.DrawSubItem, AddressOf DrawRowCell
        AddHandler rows.MouseMove, Sub(sender, e)
                                       Dim hovered = rows.GetItemAt(e.X, e.Y)
                                       If hovered IsNot Nothing Then rows.Invalidate(hovered.Bounds)
                                   End Sub
        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Padding = New Padding(16), .RowCount = 7, .ColumnCount = 1}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        For i = 0 To 6
            layout.RowStyles.Add(If(i = 3, New RowStyle(SizeType.Percent, 100), New RowStyle(SizeType.AutoSize)))
        Next
        Dim switches As New FlowLayoutPanel With {.Name = "DrivingSwitches", .AutoSize = True, .WrapContents = True, .Margin = Padding.Empty}
        switches.Controls.Add(enabledBox) : switches.Controls.Add(normalBox)
        layout.Controls.Add(switches, 0, 0)
        layout.Controls.Add(New Label With {.Name = "DrivingNotice", .Text = RuntimeNotice & " Practice and Race starts always use them; Normal launches too when chosen, but a control scheme you made in F1 2020's own Controls menu stays yours.",
                                            .AutoSize = True, .MaximumSize = New Size(900, 0), .Margin = New Padding(0, 8, 0, 12), .UseMnemonic = False}, 0, 1)

        Dim setup = Toolbar("DrivingSetup", "Setup")
        AddButton(setup.Item2, "DrivingWizard", "Binding wizard…", Sub() CaptureBinding(Nothing, False))
        AddButton(setup.Item2, "DrivingForceFeedback", "Force feedback…", Sub() ForceFeedback())
        AddButton(setup.Item2, "DrivingLiveInput", "Live input…", Sub()
                                                                      Using monitor As New DrivingInputMonitor(Me.libraryPath, presets)
                                                                          monitor.ShowDialog(Me)
                                                                      End Using
                                                                  End Sub)
        setup.Item1.Margin = New Padding(0, 0, 0, 8) : layout.Controls.Add(setup.Item1, 0, 2)
        layout.Controls.Add(rows, 0, 3)

        Dim selected = Toolbar("DrivingSelection", "Selected")
        bindKeyboard = AddButton(selected.Item2, "DrivingBindKeyboard", "Key…", Sub() CaptureBinding(SelectedAction(), True))
        bindKeyboard.AccessibleName = "Bind a keyboard key to the selected action"
        bindDevice = AddButton(selected.Item2, "DrivingBindDevice", "Device…", Sub() CaptureBinding(SelectedAction(), False))
        bindDevice.AccessibleName = "Bind a controller, wheel or pedal input to the selected action"
        calibrateButton = AddButton(selected.Item2, "DrivingCalibrate", "Calibrate…", Sub() Calibrate())
        removeButton = AddButton(selected.Item2, "DrivingRemoveBinding", "Remove", Sub()
                                                                                    model.Bindings.Remove(SelectedBinding()) : RefreshRows()
                                                                                End Sub)
        resetButton = AddButton(selected.Item2, "DrivingResetAction", "Reset action", Sub()
                                                                                       Dim action = SelectedAction()
                                                                                       model.Bindings.RemoveAll(Function(b) b.Action = action) : RefreshRows()
                                                                                   End Sub)
        selected.Item1.Margin = New Padding(0, 8, 0, 0) : layout.Controls.Add(selected.Item1, 0, 4)
        layout.Controls.Add(presetNote, 0, 5)

        Dim presetsBar = Toolbar("DrivingPresets", "Presets")
        AddButton(presetsBar.Item2, "DrivingSavePreset", "Save…", Sub() SavePreset())
        AddButton(presetsBar.Item2, "DrivingLoadPreset", "Load…", Sub() LoadPreset())
        Dim dialogButtons As New FlowLayoutPanel With {.Name = "DrivingDialogButtons", .AutoSize = True, .WrapContents = False, .Dock = DockStyle.Fill, .Margin = Padding.Empty}
        AddButton(dialogButtons, "DrivingSave", "Save", Sub() SaveAndClose())
        Dim cancel As New Button With {.Name = "DrivingCancel", .Text = "Cancel", .AutoSize = True, .DialogResult = DialogResult.Cancel}
        dialogButtons.Controls.Add(cancel) : CancelButton = cancel
        Dim footer As New TableLayoutPanel With {.Name = "DrivingFooter", .Dock = DockStyle.Fill, .AutoSize = True, .ColumnCount = 2, .RowCount = 1, .Margin = New Padding(0, 12, 0, 0)}
        footer.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100)) : footer.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        footer.Controls.Add(presetsBar.Item1) : footer.Controls.Add(dialogButtons) : layout.Controls.Add(footer, 0, 6)
        AddHandler rows.SelectedIndexChanged, Sub() UpdateSelection()
        Controls.Add(layout) : RefreshRows()
        AddHandler Shown, Sub()
                              StartHighlight()
                              If loadProblem IsNot Nothing Then MessageBox.Show(Me, loadProblem, "Driving controls", MessageBoxButtons.OK, MessageBoxIcon.Warning)
                          End Sub
        AddHandler pollTimer.Tick, Sub() PollHighlight()
    End Sub

    Private Sub StartHighlight()
        Try
            input = New DrivingInput(libraryPath, Handle)
            pollTimer.Start()
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is DllNotFoundException OrElse TypeOf ex Is BadImageFormatException OrElse TypeOf ex Is EntryPointNotFoundException
            ' No live highlight without the input library; binding still works through the wizard's own message.
        End Try
    End Sub

    Private Sub PollHighlight()
        If input Is Nothing Then Return
        Dim samples As New Dictionary(Of String, DrivingInput.Sample)(StringComparer.OrdinalIgnoreCase)
        For Each device In input.Devices
            samples(device.Id) = input.Read(device)
        Next
        Dim focused = ContainsFocus
        ShowActive(samples, Function(key) focused AndAlso GetAsyncKeyState(key) < 0)
    End Sub

    ' Colours each bound row whose input is pressed or moved now with the launcher's accent; also used by tests.
    ' The first connected sample of each device is its rest.
    Public Sub ShowActive(samples As IReadOnlyDictionary(Of String, DrivingInput.Sample), keyDown As Func(Of Integer, Boolean))
        For Each pair In samples
            If pair.Value.Connected <> 0UI AndAlso Not rests.ContainsKey(pair.Key) Then rests(pair.Key) = DrivingCapture.Clone(pair.Value)
        Next
        Dim accent = LauncherAppearance.Accent
        Dim accentText = If(accent.GetBrightness() > 0.5F, Color.Black, Color.White)
        rows.BeginUpdate()
        For Each row As ListViewItem In rows.Items
            Dim binding = TryCast(row.Tag, DrivingBinding)
            Dim sample = DrivingInput.Sample.Empty(), rest = DrivingInput.Sample.Empty()
            Dim active As Boolean
            If binding Is Nothing Then
                active = False
            ElseIf binding.Keyboard Then
                active = keyDown IsNot Nothing AndAlso keyDown(Convert.ToInt32(binding.Input.Substring(10), 16))
            Else
                active = samples.TryGetValue(binding.DeviceId, sample) AndAlso rests.TryGetValue(binding.DeviceId, rest) AndAlso DrivingCapture.Active(binding, sample, rest)
            End If
            Dim back = If(active, accent, rows.BackColor), fore = If(active, accentText, rows.ForeColor)
            If row.BackColor <> back Then row.BackColor = back
            If row.ForeColor <> fore Then row.ForeColor = fore
        Next
        rows.EndUpdate()
    End Sub

    ' A lit row keeps the accent when selected; otherwise the selection colour, else the row's own colours.
    Private Sub DrawRowCell(sender As Object, e As DrawListViewSubItemEventArgs)
        Dim lit = e.Item.BackColor = LauncherAppearance.Accent AndAlso e.Item.Tag IsNot Nothing
        Dim back = If(lit, e.Item.BackColor, If(e.Item.Selected, SystemColors.Highlight, rows.BackColor))
        Dim fore = If(lit, e.Item.ForeColor, If(e.Item.Selected, SystemColors.HighlightText, rows.ForeColor))
        Using brush As New SolidBrush(back)
            e.Graphics.FillRectangle(brush, e.Bounds)
        End Using
        Dim text = If(e.SubItem IsNot Nothing, e.SubItem.Text, e.Item.Text)
        Dim area = Rectangle.FromLTRB(e.Bounds.Left + 6, e.Bounds.Top, e.Bounds.Right - 2, e.Bounds.Bottom)
        TextRenderer.DrawText(e.Graphics, text, rows.Font, area, fore, TextFormatFlags.Left Or TextFormatFlags.VerticalCenter Or TextFormatFlags.EndEllipsis Or TextFormatFlags.SingleLine Or TextFormatFlags.NoPrefix)
        If e.ColumnIndex = 0 AndAlso e.Item.Focused AndAlso rows.Focused AndAlso e.Item.Selected Then ControlPaint.DrawFocusRectangle(e.Graphics, e.Item.Bounds, fore, back)
    End Sub

    ' Rows lit by the live highlight (their F1 2020 action names), for tests.
    Public ReadOnly Property HighlightedActions As IReadOnlyList(Of String)
        Get
            Return rows.Items.Cast(Of ListViewItem)().Where(Function(r) r.BackColor = LauncherAppearance.Accent AndAlso r.Tag IsNot Nothing).Select(Function(r) r.Name).ToArray()
        End Get
    End Property

    ' The rows as shown (action label, device, input), for tests.
    Public ReadOnly Property RowTexts As IReadOnlyList(Of String)
        Get
            Return rows.Items.Cast(Of ListViewItem)().Select(Function(r) String.Join(" | ", r.SubItems.Cast(Of ListViewItem.ListViewSubItem)().Select(Function(s) s.Text))).ToArray()
        End Get
    End Property

    Public ReadOnly Property PresetNoteText As String
        Get
            Return presetNote.Text
        End Get
    End Property

    Protected Overrides Sub Dispose(disposing As Boolean)
        If disposing Then pollTimer.Dispose() : input?.Dispose() : input = Nothing
        MyBase.Dispose(disposing)
    End Sub

    ' The bindings as edited, for tests and the caller.
    Public ReadOnly Property Current As DrivingControls
        Get
            ReadOptions()
            Return model
        End Get
    End Property

    Private Function AddButton(panel As FlowLayoutPanel, name As String, label As String, run As Action) As Button
        Dim button As New Button With {.Name = name, .Text = label, .AutoSize = True}
        AddHandler button.Click, Sub() Guard(run)
        panel.Controls.Add(button)
        Return button
    End Function

    Private Shared Function Toolbar(name As String, caption As String) As Tuple(Of TableLayoutPanel, FlowLayoutPanel)
        Dim row As New TableLayoutPanel With {.Name = name, .Dock = DockStyle.Fill, .AutoSize = True, .ColumnCount = 2, .RowCount = 1, .Margin = Padding.Empty}
        row.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize)) : row.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        Dim buttons As New FlowLayoutPanel With {.Name = name & "Actions", .Dock = DockStyle.Fill, .AutoSize = True, .WrapContents = False, .Margin = Padding.Empty}
        row.Controls.Add(New Label With {.Text = caption, .AutoSize = True, .MinimumSize = New Size(80, 0), .Anchor = AnchorStyles.Left, .Margin = New Padding(0, 0, 8, 0)})
        row.Controls.Add(buttons)
        Return Tuple.Create(row, buttons)
    End Function

    Private Sub Guard(run As Action)
        Try
            run()
        Catch ex As IOException
            MessageBox.Show(Me, ex.Message, "Driving controls", MessageBoxButtons.OK, MessageBoxIcon.Warning)
        Catch ex As UnauthorizedAccessException
            MessageBox.Show(Me, ex.Message, "Driving controls", MessageBoxButtons.OK, MessageBoxIcon.Warning)
        End Try
    End Sub

    Private Function SelectedAction() As String
        If rows.SelectedItems.Count <> 1 Then Throw New IOException("Select an action first.")
        Return rows.SelectedItems(0).Name
    End Function

    Private Function SelectedBinding() As DrivingBinding
        Dim binding = If(rows.SelectedItems.Count = 1, TryCast(rows.SelectedItems(0).Tag, DrivingBinding), Nothing)
        If binding Is Nothing Then Throw New IOException("Select a launcher binding first.")
        Return binding
    End Function

    ' Selects an action's first row, for tests.
    Public Sub SelectAction(action As String)
        Dim row = rows.Items.Cast(Of ListViewItem)().First(Function(r) r.Name = action)
        row.Selected = True : row.Focused = True
    End Sub

    Private Sub RefreshRows()
        Dim selectedAction = If(rows.SelectedItems.Count = 1, rows.SelectedItems(0).Name, DrivingControls.Actions(0))
        Dim selectedDevice = If(rows.SelectedItems.Count = 1, TryCast(rows.SelectedItems(0).Tag, DrivingBinding)?.DeviceId, Nothing)
        rows.BeginUpdate() : rows.Items.Clear()
        For Each action In DrivingControls.Actions
            Dim bound = model.Bindings.Where(Function(b) b.Action = action).OrderBy(Function(b) Not b.Keyboard).ToArray()
            For Each binding In If(bound.Length = 0, New DrivingBinding() {Nothing}, bound)
                Dim row As New ListViewItem(DrivingControls.Label(action)) With {.Name = action, .Tag = binding}
                Dim reached = binding Is Nothing OrElse presets.Count = 0 OrElse presets.Has(binding.DeviceType) OrElse SessionPresets.CanAdd(binding.DeviceType)
                row.SubItems.Add(If(binding Is Nothing, "F1 2020's binding", binding.Device & If(reached, "", " (no F1 2020 preset)")))
                row.SubItems.Add(If(binding Is Nothing, "—", DrivingCapture.InputDescription(binding)))
                row.SubItems.Add(If(binding Is Nothing OrElse binding.Keyboard, "—", binding.DeadZone.ToString("P0", CultureInfo.CurrentCulture)))
                row.SubItems.Add(If(binding Is Nothing OrElse binding.Keyboard, "—", binding.Saturation.ToString("P0", CultureInfo.CurrentCulture)))
                row.ToolTipText = If(binding Is Nothing, "No launcher binding: F1 2020's preset is used (" & action & ").", action & ": " & DrivingCapture.Description(binding) & Environment.NewLine & binding.DeviceId)
                rows.Items.Add(row)
                row.Selected = action = selectedAction AndAlso String.Equals(binding?.DeviceId, selectedDevice, StringComparison.OrdinalIgnoreCase)
            Next
        Next
        rows.EndUpdate()
        If rows.SelectedItems.Count = 0 Then
            Dim fallback = rows.Items.Cast(Of ListViewItem)().FirstOrDefault(Function(r) r.Name = selectedAction)
            If fallback IsNot Nothing Then fallback.Selected = True
        End If
        UpdatePresetNote()
        UpdateSelection()
    End Sub

    ' Devices F1 2020 has no preset for: a session adds one for a DirectInput device with bindings here
    ' (SessionPresets.AddedPreset); one with force feedback only keeps F1 2020's default (SessionPresets.Unmatched).
    Private Sub UpdatePresetNote()
        Dim notes As New List(Of String)
        If presets.Count > 0 Then
            Dim own = model.Devices().Where(Function(d) Not presets.Has(d.Type)).ToArray()
            Dim added = own.Where(Function(d) SessionPresets.CanAdd(d.Type) AndAlso model.Bindings.Any(Function(b) String.Equals(b.DeviceType, d.Type, StringComparison.OrdinalIgnoreCase))).
                Select(Function(d) d.Name).Distinct().ToArray()
            Dim missing = own.Select(Function(d) d.Name).Distinct().Except(added).ToArray()
            If added.Length > 0 Then notes.Add("F1 2020 has no preset of its own for " & String.Join(", ", added) & ", so sessions add one with the actions bound here; actions not bound here don't work on it.")
            If missing.Length > 0 Then notes.Add("F1 2020 has no preset of its own for " & String.Join(", ", missing) & " and uses its default for it; bind its controls here, and sessions add one with them.")
        End If
        presetNote.Text = String.Join(" ", notes)
        presetNote.Visible = notes.Count > 0
    End Sub

    Private Sub UpdateSelection()
        Dim selected = If(rows.SelectedItems.Count = 1, rows.SelectedItems(0), Nothing)
        Dim binding = TryCast(selected?.Tag, DrivingBinding)
        bindKeyboard.Enabled = selected IsNot Nothing : bindDevice.Enabled = selected IsNot Nothing
        calibrateButton.Enabled = binding IsNot Nothing AndAlso Not binding.Keyboard
        removeButton.Enabled = binding IsNot Nothing
        resetButton.Enabled = selected IsNot Nothing AndAlso model.Bindings.Any(Function(b) b.Action = selected.Name)
    End Sub

    Private Sub CaptureBinding(action As String, keyboard As Boolean)
        Using dialog As New DrivingBindingForm(libraryPath, action, keyboard, model.ListenAllDevices)
            If dialog.ShowDialog(Me) <> DialogResult.OK Then Return
            model.ListenAllDevices = dialog.ListenAllDevices
            ApplyBindings(dialog.Bindings)
        End Using
    End Sub

    ' Adds captured bindings (the wizard's or one action's); also used by tests.
    Public Sub ApplyBindings(captured As IEnumerable(Of DrivingBinding))
        Dim any = False
        For Each binding In captured
            model.Assign(binding) : any = True
        Next
        If any Then enabledBox.Checked = True
        RefreshRows()
    End Sub

    Private Sub Calibrate()
        Dim binding = SelectedBinding()
        If binding.Keyboard Then Throw New IOException("Select a controller, wheel or pedal binding to calibrate.")
        Using dialog As New DrivingCalibrationForm(binding)
            If dialog.ShowDialog(Me) = DialogResult.OK Then model.Assign(dialog.Binding) : RefreshRows()
        End Using
    End Sub

    Private Sub ForceFeedback()
        Using dialog As New ForceFeedbackForm(model, presets, libraryPath)
            If dialog.ShowDialog(Me) = DialogResult.OK Then
                If model.Feedback.Count > 0 Then enabledBox.Checked = True
                RefreshRows()
            End If
        End Using
    End Sub

    Private Sub SavePreset()
        Dim folder = DrivingControls.PresetsPath(context)
        SafeFiles.NoLinks(folder) : Directory.CreateDirectory(folder)
        Using dialog As New SaveFileDialog With {.Title = "Save driving preset", .Filter = "Driving presets (*.json)|*.json", .DefaultExt = "json",
                                                 .AddExtension = True, .InitialDirectory = folder, .FileName = "Driving controls.json", .OverwritePrompt = True}
            If dialog.ShowDialog(Me) <> DialogResult.OK Then Return
            ReadOptions() : model.SaveFile(dialog.FileName)
        End Using
    End Sub

    Private Sub LoadPreset()
        Using dialog As New OpenFileDialog With {.Title = "Load driving preset", .Filter = "Driving presets (*.json)|*.json", .InitialDirectory = DrivingControls.PresetsPath(context)}
            If dialog.ShowDialog(Me) <> DialogResult.OK Then Return
            UsePreset(DrivingControls.LoadFile(dialog.FileName))
        End Using
    End Sub

    ' Replaces the edited bindings with a loaded preset; nothing is saved until Save.
    Public Sub UsePreset(loaded As DrivingControls)
        model = loaded : enabledBox.Checked = loaded.Enabled : normalBox.Checked = loaded.NormalLaunch : RefreshRows()
    End Sub

    Private Sub ReadOptions()
        model.Enabled = enabledBox.Checked
        model.NormalLaunch = normalBox.Checked
    End Sub

    Private Sub SaveAndClose()
        ReadOptions() : model.Save(context)
        DialogResult = DialogResult.OK : Close()
    End Sub
End Class

Public NotInheritable Class DrivingCalibrationForm
    Inherits LauncherForm

    Private ReadOnly original As DrivingBinding
    Private ReadOnly direction As New ComboBox With {.Name = "CalibrationDirection", .AccessibleName = "Axis direction", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 240}
    Private ReadOnly dead As New NumericUpDown With {.Name = "DeadZonePercent", .AccessibleName = "Dead zone percent", .Minimum = 0, .Maximum = 90, .DecimalPlaces = 2, .Width = 92, .Anchor = AnchorStyles.Right}
    Private ReadOnly saturationBox As New NumericUpDown With {.Name = "SaturationPercent", .AccessibleName = "Saturation percent", .Minimum = 10, .Maximum = 100, .DecimalPlaces = 2, .Width = 92, .Anchor = AnchorStyles.Right}

    Public Sub New(binding As DrivingBinding)
        original = binding
        Text = "Calibration — " & DrivingControls.Label(binding.Action) : ClientSize = New Size(650, 420) : MinimumSize = Size
        StartPosition = FormStartPosition.CenterParent : AutoScaleMode = AutoScaleMode.Dpi
        direction.Items.AddRange({"Pedal or lever (increases)", "Pedal or lever (decreases)", "Centered axis, lower half", "Centered axis, upper half"})
        direction.SelectedIndex = Math.Max(0, Array.IndexOf(DrivingControls.Calibrations, binding.Calibration))
        dead.Value = binding.DeadZone * 100D : saturationBox.Value = binding.Saturation * 100D
        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Padding = New Padding(20), .ColumnCount = 2, .RowCount = 5}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize)) : layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        For i = 0 To 4
            layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        Next
        layout.Controls.Add(New Label With {.Text = "Axis direction", .AutoSize = True, .Anchor = AnchorStyles.Left}, 0, 0) : layout.Controls.Add(direction, 1, 0)
        layout.Controls.Add(New Label With {.Text = "Dead zone (%)", .AutoSize = True, .Anchor = AnchorStyles.Left}, 0, 1) : layout.Controls.Add(Slider(dead, "DeadZone"), 1, 1)
        layout.Controls.Add(New Label With {.Text = "Saturation (%)", .AutoSize = True, .Anchor = AnchorStyles.Left}, 0, 2) : layout.Controls.Add(Slider(saturationBox, "Saturation"), 1, 2)
        Dim initial = DrivingControls.DefaultCalibration(binding.Action)
        Dim help As New Label With {.Text = "Dead zone ignores input near rest. Saturation is the travel needed for full output: 100% uses all of it; lower makes the control more sensitive. Defaults are 0% and 100%, as in F1 2020's presets. The dead zone must stay below saturation. F1 2020's own steering, throttle and brake settings (linearity among them) still apply on top." & Environment.NewLine & Environment.NewLine &
            "A centered axis (steering, sticks) uses half its travel per action; a pedal or lever uses its full travel.", .AutoSize = True, .MaximumSize = New Size(600, 0), .Margin = New Padding(3, 10, 3, 12)}
        layout.Controls.Add(help, 0, 3) : layout.SetColumnSpan(help, 2)
        Dim ok As New Button With {.Name = "CalibrationApply", .Text = "Apply", .AutoSize = True}
        AddHandler ok.Click, Sub()
                                 If dead.Value >= saturationBox.Value Then MessageBox.Show(Me, "The dead zone must be below saturation.") : Return
                                 Dim check As New DrivingControls With {.Bindings = New List(Of DrivingBinding) From {Me.Binding}}
                                 Try
                                     check.Validate()
                                 Catch ex As IOException
                                     MessageBox.Show(Me, ex.Message) : Return
                                 End Try
                                 Dim found = check.Problems()
                                 If found.Count > 0 Then MessageBox.Show(Me, String.Join(Environment.NewLine, found)) : Return
                                 DialogResult = DialogResult.OK : Close()
                             End Sub
        Dim reset As New Button With {.Name = "CalibrationReset", .Text = "Reset to " & Percent(initial.DeadZone) & " / " & Percent(initial.Saturation), .AutoSize = True}
        AddHandler reset.Click, Sub()
                                    dead.Value = initial.DeadZone * 100D : saturationBox.Value = initial.Saturation * 100D
                                End Sub
        Dim cancel As New Button With {.Text = "Cancel", .AutoSize = True, .DialogResult = DialogResult.Cancel}
        CancelButton = cancel
        Dim buttons As New FlowLayoutPanel With {.Dock = DockStyle.Fill, .AutoSize = True, .WrapContents = True}
        buttons.Controls.AddRange({ok, reset, cancel}) : layout.Controls.Add(buttons, 0, 4) : layout.SetColumnSpan(buttons, 2) : Controls.Add(layout)
    End Sub

    Public ReadOnly Property Binding As DrivingBinding
        Get
            Dim result = original.Copy()
            result.Calibration = DrivingControls.Calibrations(direction.SelectedIndex)
            result.DeadZone = dead.Value / 100D : result.Saturation = saturationBox.Value / 100D
            Return result
        End Get
    End Property

    Private Shared Function Percent(value As Decimal) As String
        Return (value * 100D).ToString("0.##", CultureInfo.CurrentCulture) & "%"
    End Function

    ' A slider beside a number box, kept in step.
    Friend Shared Function Slider(number As NumericUpDown, name As String) As Control
        Dim track As New TrackBar With {.Name = name & "Slider", .AccessibleName = number.AccessibleName, .Minimum = CInt(number.Minimum), .Maximum = CInt(number.Maximum),
                                        .Value = CInt(Math.Round(number.Value)), .SmallChange = 1, .LargeChange = 10, .TickStyle = TickStyle.None, .AutoSize = False, .Dock = DockStyle.Fill, .Margin = Padding.Empty}
        Dim panel As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Height = 38, .MinimumSize = New Size(240, 38), .ColumnCount = 2, .RowCount = 1, .Margin = Padding.Empty}
        panel.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100)) : panel.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize))
        panel.RowStyles.Add(New RowStyle(SizeType.Percent, 100))
        panel.Controls.Add(track) : panel.Controls.Add(number)
        Dim synchronizing = False
        AddHandler track.ValueChanged, Sub()
                                           If Not synchronizing Then number.Value = track.Value
                                       End Sub
        AddHandler number.ValueChanged, Sub()
                                            synchronizing = True
                                            Try
                                                track.Value = CInt(Math.Round(number.Value))
                                            Finally
                                                synchronizing = False
                                            End Try
                                        End Sub
        Return panel
    End Function
End Class

' Force feedback…: each wheel's values for sessions, the <ForceFeedback> of its F1 2020 preset, which F1 2020's
' Vibration & Force Feedback settings start from. A wheel without launcher values keeps its preset's.
Public NotInheritable Class ForceFeedbackForm
    Inherits LauncherForm

    Private ReadOnly model As DrivingControls
    Private ReadOnly presets As ControllerPresets
    Private ReadOnly libraryPath As String
    Private ReadOnly working As New List(Of DrivingFeedback)
    Private ReadOnly wheels As New List(Of (Type As String, Name As String))
    Private ReadOnly wheelBox As New ComboBox With {.Name = "FeedbackWheel", .AccessibleName = "Wheel", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 460}
    Private ReadOnly useBox As New CheckBox With {.Name = "FeedbackSet", .Text = "Set this wheel's force feedback for sessions", .AutoSize = True}
    Private ReadOnly strength As New NumericUpDown With {.Name = "FeedbackStrength", .AccessibleName = "Vibration and force feedback strength", .Minimum = 0, .Maximum = DrivingFeedback.MaximumStrength, .Width = 92, .Anchor = AnchorStyles.Right}
    Private ReadOnly onTrack As New NumericUpDown With {.Name = "FeedbackOnTrack", .AccessibleName = "On track effects", .Minimum = 0, .Maximum = DrivingFeedback.MaximumEffect, .Width = 92, .Anchor = AnchorStyles.Right}
    Private ReadOnly rumble As New NumericUpDown With {.Name = "FeedbackRumble", .AccessibleName = "Rumble strip effects", .Minimum = 0, .Maximum = DrivingFeedback.MaximumEffect, .Width = 92, .Anchor = AnchorStyles.Right}
    Private ReadOnly offTrack As New NumericUpDown With {.Name = "FeedbackOffTrack", .AccessibleName = "Off track effects", .Minimum = 0, .Maximum = DrivingFeedback.MaximumEffect, .Width = 92, .Anchor = AnchorStyles.Right}
    Private ReadOnly damper As New NumericUpDown With {.Name = "FeedbackDamper", .AccessibleName = "Wheel damper", .Minimum = 0, .Maximum = DrivingFeedback.MaximumEffect, .Width = 92, .Anchor = AnchorStyles.Right}
    Private ReadOnly understeer As New CheckBox With {.Name = "FeedbackUndersteer", .Text = "Understeer enhance", .AutoSize = True}
    Private ReadOnly note As New Label With {.Name = "FeedbackNote", .AutoSize = True, .MaximumSize = New Size(600, 0), .Margin = New Padding(3, 8, 3, 8), .UseMnemonic = False}
    Private ReadOnly valueRows As New List(Of Control)
    Private current As Integer = -1
    Private updating As Boolean

    Public Sub New(model As DrivingControls, presets As ControllerPresets, Optional libraryPath As String = Nothing)
        Me.model = model : Me.presets = presets : Me.libraryPath = libraryPath
        working.AddRange(model.Feedback.Select(Function(f) f.Copy()))
        Text = "F12020VR — Force feedback" : ClientSize = New Size(680, 560) : MinimumSize = New Size(600, 520)
        StartPosition = FormStartPosition.CenterParent : AutoScaleMode = AutoScaleMode.Dpi : MinimizeBox = False : MaximizeBox = False
        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Padding = New Padding(20), .ColumnCount = 2, .RowCount = 11, .AutoScroll = True}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.AutoSize)) : layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        For i = 0 To 10
            layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        Next
        Dim intro As New Label With {.Text = "F1 2020 starts each wheel's Vibration & Force Feedback settings from its preset. Values set here go into that preset for each session; a wheel without them keeps F1 2020's.", .AutoSize = True, .MaximumSize = New Size(620, 0), .Margin = New Padding(3, 0, 3, 10), .UseMnemonic = False}
        layout.Controls.Add(intro, 0, 0) : layout.SetColumnSpan(intro, 2)
        layout.Controls.Add(New Label With {.Text = "Wheel", .AutoSize = True, .Anchor = AnchorStyles.Left}, 0, 1) : layout.Controls.Add(wheelBox, 1, 1)
        layout.Controls.Add(useBox, 0, 2) : layout.SetColumnSpan(useBox, 2)
        Dim add = Sub(label As String, number As NumericUpDown, row As Integer)
                      Dim caption As New Label With {.Text = label, .AutoSize = True, .Anchor = AnchorStyles.Left}
                      Dim slider = DrivingCalibrationForm.Slider(number, number.Name)
                      layout.Controls.Add(caption, 0, row) : layout.Controls.Add(slider, 1, row)
                      valueRows.Add(caption) : valueRows.Add(slider)
                  End Sub
        add("Strength", strength, 3) : add("On track effects", onTrack, 4) : add("Rumble strip effects", rumble, 5)
        add("Off track effects", offTrack, 6) : add("Wheel damper", damper, 7)
        layout.Controls.Add(understeer, 1, 8) : valueRows.Add(understeer)
        layout.Controls.Add(note, 0, 9) : layout.SetColumnSpan(note, 2)
        Dim apply As New Button With {.Name = "FeedbackApply", .Text = "Apply", .AutoSize = True}
        AddHandler apply.Click, Sub() ApplyValues()
        Dim restore As New Button With {.Name = "FeedbackPreset", .Text = "Use F1 2020's values", .AutoSize = True}
        AddHandler restore.Click, Sub() useBox.Checked = False
        Dim cancel As New Button With {.Text = "Cancel", .AutoSize = True, .DialogResult = DialogResult.Cancel}
        CancelButton = cancel
        Dim buttons As New FlowLayoutPanel With {.Dock = DockStyle.Fill, .AutoSize = True, .WrapContents = True}
        buttons.Controls.AddRange({apply, restore, cancel}) : layout.Controls.Add(buttons, 0, 10) : layout.SetColumnSpan(buttons, 2)
        Controls.Add(layout)
        AddHandler wheelBox.SelectedIndexChanged, Sub() ShowWheel()
        AddHandler useBox.CheckedChanged, Sub()
                                              If updating Then Return
                                              ShowValues(If(useBox.Checked, CurrentValues(), Stock(wheels(current).Type, wheels(current).Name)))
                                          End Sub
        ListWheels(Nothing)
        AddHandler Shown, Sub() ListConnected()
    End Sub

    ' The wheels listed: the launcher's, then connected DirectInput devices (not Xbox controllers).
    Public Sub ListWheels(connected As IEnumerable(Of DrivingInput.Device))
        Dim keep = If(current >= 0 AndAlso current < wheels.Count, wheels(current).Type, Nothing)
        StoreShown()
        Dim list As New List(Of (Type As String, Name As String))(working.Select(Function(f) (f.DeviceType, f.Device)))
        For Each device In If(connected, Array.Empty(Of DrivingInput.Device)())
            If device.Xbox OrElse String.IsNullOrEmpty(device.Product) OrElse list.Any(Function(w) String.Equals(w.Type, device.Product, StringComparison.OrdinalIgnoreCase)) Then Continue For
            list.Add((device.Product, device.Name))
        Next
        updating = True
        wheels.Clear() : wheels.AddRange(list) : wheelBox.Items.Clear()
        For Each wheel In wheels
            wheelBox.Items.Add(wheel.Name & If(presets.Count = 0 OrElse presets.Has(wheel.Type), "", " (no F1 2020 preset)"))
        Next
        current = -1
        updating = False
        If wheels.Count = 0 Then
            note.Text = "Connect your wheel: it shows here when Windows sees it."
            For Each item In valueRows.Append(useBox)
                item.Enabled = False
            Next
            Return
        End If
        Dim index = If(keep Is Nothing, 0, Math.Max(0, wheels.FindIndex(Function(w) String.Equals(w.Type, keep, StringComparison.OrdinalIgnoreCase))))
        If wheelBox.SelectedIndex = index Then ShowWheel() Else wheelBox.SelectedIndex = index
    End Sub

    Private Sub ListConnected()
        Try
            Using input As New DrivingInput(If(libraryPath, ""), Handle)
                ListWheels(input.Devices.ToArray())
            End Using
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is DllNotFoundException OrElse TypeOf ex Is BadImageFormatException OrElse TypeOf ex Is EntryPointNotFoundException OrElse TypeOf ex Is ArgumentException
            ' Only the launcher's wheels are listed without the input library.
        End Try
    End Sub

    ' Selects a wheel by its product GUID, for tests.
    Public Sub SelectWheel(type As String)
        wheelBox.SelectedIndex = wheels.FindIndex(Function(w) String.Equals(w.Type, type, StringComparison.OrdinalIgnoreCase))
    End Sub

    Public ReadOnly Property NoteText As String
        Get
            Return note.Text
        End Get
    End Property

    ' Sets the current values, for tests.
    Public Sub SetValues(value As DrivingFeedback)
        useBox.Checked = True : ShowValues(value)
    End Sub

    Private Function Stock(type As String, name As String) As DrivingFeedback
        Dim value = presets.StockFeedback(type)
        If value Is Nothing Then value = New DrivingFeedback()
        value.DeviceType = type : value.Device = name
        Return value
    End Function

    Private Sub ShowWheel()
        If updating OrElse wheelBox.SelectedIndex < 0 Then Return
        StoreShown()
        current = wheelBox.SelectedIndex
        Dim wheel = wheels(current)
        Dim saved = working.FirstOrDefault(Function(f) String.Equals(f.DeviceType, wheel.Type, StringComparison.OrdinalIgnoreCase))
        updating = True
        useBox.Checked = saved IsNot Nothing
        updating = False
        ShowValues(If(saved, Stock(wheel.Type, wheel.Name)))
        Dim reached = presets.Count = 0 OrElse presets.Has(wheel.Type)
        Dim bound = model.Bindings.Any(Function(b) String.Equals(b.DeviceType, wheel.Type, StringComparison.OrdinalIgnoreCase))
        note.Text = If(Not reached, If(SessionPresets.CanAdd(wheel.Type) AndAlso bound, "F1 2020 has no preset of its own for this wheel, so sessions add one with its bindings and these values.",
                                       "F1 2020 has no preset of its own for this wheel: once its controls are bound here, sessions add one with them and these values."),
                       If(presets.StockFeedback(wheel.Type) Is Nothing, "F1 2020's preset for this wheel has no force feedback values; it uses its own defaults.",
                          "F1 2020's preset values: " & Describe(Stock(wheel.Type, wheel.Name)) & "."))
        useBox.Enabled = True
    End Sub

    Private Sub ShowValues(value As DrivingFeedback)
        strength.Value = value.Strength : onTrack.Value = value.OnTrack : rumble.Value = value.Rumblestrip
        offTrack.Value = value.OffTrack : damper.Value = value.WheelWeight : understeer.Checked = value.UndersteerEnhance
        For Each item In valueRows
            item.Enabled = useBox.Checked
        Next
    End Sub

    Private Function CurrentValues() As DrivingFeedback
        Dim wheel = wheels(current)
        Return New DrivingFeedback With {.DeviceType = wheel.Type, .Device = wheel.Name, .Strength = CInt(strength.Value), .OnTrack = CInt(onTrack.Value), .Rumblestrip = CInt(rumble.Value),
                                         .OffTrack = CInt(offTrack.Value), .WheelWeight = CInt(damper.Value), .UndersteerEnhance = understeer.Checked}
    End Function

    ' Keeps what the current wheel's controls say before another wheel is current.
    Private Sub StoreShown()
        If current < 0 OrElse current >= wheels.Count Then Return
        Dim type = wheels(current).Type
        working.RemoveAll(Function(f) String.Equals(f.DeviceType, type, StringComparison.OrdinalIgnoreCase))
        If useBox.Checked Then working.Add(CurrentValues())
    End Sub

    Private Shared Function Describe(value As DrivingFeedback) As String
        Return "strength " & value.Strength & ", on track " & value.OnTrack & ", rumble strips " & value.Rumblestrip & ", off track " & value.OffTrack &
               ", wheel damper " & value.WheelWeight & ", understeer enhance " & If(value.UndersteerEnhance, "on", "off")
    End Function

    ' Apply: the edited wheels become the controls window's; that window saves them with Save.
    Public Sub ApplyValues()
        StoreShown()
        Dim check As New DrivingControls With {.Feedback = working.Select(Function(f) f.Copy()).ToList()}
        check.Validate()
        model.Feedback = check.Feedback
        DialogResult = DialogResult.OK : Close()
    End Sub
End Class

' The binding wizard (all batches) or one action's rebinding. Reads input non-exclusively through
' payload\driving_input.dll; F1 2020 is not involved. From DIRT3VR launcher/DrivingControlsForm.vb (8b14acf).
Public NotInheritable Class DrivingBindingForm
    Inherits LauncherForm

    Private ReadOnly libraryPath As String
    Private ReadOnly wizard As DrivingWizard
    Private ReadOnly batchLabel As New Label With {.Name = "WizardBatch", .AutoSize = True, .MaximumSize = New Size(620, 0)}
    Private ReadOnly heading As New Label With {.Name = "WizardHeading", .AutoSize = True, .UseMnemonic = False}
    Private ReadOnly instruction As New Label With {.Name = "WizardInstruction", .AutoSize = True, .MaximumSize = New Size(620, 0)}
    Private ReadOnly status As New Label With {.Name = "WizardStatus", .AutoSize = True, .MaximumSize = New Size(620, 0), .UseMnemonic = False}
    Private ReadOnly source As New ComboBox With {.Name = "WizardSource", .AccessibleName = "Input source", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 250}
    Private ReadOnly devices As New ComboBox With {.Name = "WizardDevices", .AccessibleName = "Device", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 500}
    Private ReadOnly allDevices As New CheckBox With {.Name = "WizardAllDevices", .Text = "Detect inputs from all connected devices", .Checked = True, .AutoSize = True}
    Private ReadOnly filter As New ComboBox With {.Name = "WizardFilter", .AccessibleName = "Input kind", .DropDownStyle = ComboBoxStyle.DropDownList, .Width = 200}
    Private ReadOnly refreshButton As New Button With {.Name = "WizardRefresh", .Text = "Refresh devices", .AutoSize = True}
    Private ReadOnly captureButtons As New FlowLayoutPanel With {.Name = "WizardCaptureButtons", .AutoSize = True}
    Private ReadOnly batchButtons As New FlowLayoutPanel With {.Name = "WizardBatchButtons", .AutoSize = True, .Visible = False}
    Private ReadOnly bindBatch As New Button With {.Name = "WizardBindBatch", .AutoSize = True}
    Private ReadOnly pollTimer As New Timer With {.Interval = 40}
    Private ReadOnly captures As New Dictionary(Of String, DrivingCapture)
    Private input As DrivingInput
    Private active As DrivingCapture
    Private held As Keys
    Private releaseAt As Long = -1
    Private pendingKey As DrivingBinding
    Private updating As Boolean
    Private inputFailure As String

    <DllImport("user32.dll")> Private Shared Function GetAsyncKeyState(key As Integer) As Short
    End Function

    Public Sub New(libraryPath As String, action As String, keyboard As Boolean, Optional listenAllDevices As Boolean = True)
        Me.libraryPath = libraryPath
        wizard = New DrivingWizard(If(action Is Nothing, DrivingControls.WizardBatches, New DrivingWizardBatch() {New DrivingWizardBatch(action, action, {action})}))
        batchLabel.Visible = wizard.Batches.Count > 1
        allDevices.Checked = listenAllDevices
        heading.Font = New Font(SystemFonts.MessageBoxFont.FontFamily, 22, FontStyle.Bold)
        Text = If(action Is Nothing, "F12020VR — Binding wizard", "F12020VR — Bind " & DrivingControls.Label(action)) : ClientSize = New Size(680, 480) : MinimumSize = New Size(600, 480)
        StartPosition = FormStartPosition.CenterParent : AutoScaleMode = AutoScaleMode.Dpi
        source.Items.AddRange({"Controller / wheel / pedals", "Keyboard"}) : source.SelectedIndex = If(keyboard, 1, 0)
        filter.Items.AddRange({"Automatic input", "Axis only", "Button / hat only"}) : filter.SelectedIndex = 0
        Dim panel As New FlowLayoutPanel With {.Dock = DockStyle.Fill, .FlowDirection = FlowDirection.TopDown, .WrapContents = False, .AutoScroll = True, .Padding = New Padding(20)}
        AddHandler refreshButton.Click, Sub() RefreshDevices()
        Dim skip As New Button With {.Name = "WizardSkip", .Text = "Skip / keep current", .AutoSize = True}
        AddHandler skip.Click, Sub() NextStep(Nothing)
        Dim retry As New Button With {.Name = "WizardRetry", .Text = "Try again", .AutoSize = True}
        AddHandler retry.Click, Sub() BeginStep()
        ' Escape is a valid F1 2020 binding (Pause), so no Form.CancelButton.
        Dim cancel As New Button With {.Name = "WizardCancel", .Text = "Cancel", .AutoSize = True}
        AddHandler cancel.Click, Sub() Finish()
        captureButtons.Controls.AddRange({skip, retry, cancel})
        AddHandler bindBatch.Click, Sub()
                                        wizard.Accept() : BeginStep()
                                    End Sub
        Dim skipBatch As New Button With {.Name = "WizardSkipBatch", .Text = "Skip batch", .AutoSize = True}
        AddHandler skipBatch.Click, Sub()
                                        wizard.Skip()
                                        If wizard.Done Then Finish() Else BeginStep()
                                    End Sub
        Dim finishButton As New Button With {.Name = "WizardFinish", .Text = "Finish", .AutoSize = True}
        AddHandler finishButton.Click, Sub() Finish()
        batchButtons.Controls.AddRange({bindBatch, skipBatch, finishButton})
        panel.Controls.AddRange({batchLabel, heading, source, allDevices, devices, filter, refreshButton, instruction, status, captureButtons, batchButtons})
        Controls.Add(panel)
        AddHandler source.SelectedIndexChanged, Sub() BeginStep()
        AddHandler devices.SelectedIndexChanged, Sub()
                                                     If updating Then Return
                                                     If devices.SelectedIndex = 0 AndAlso Not allDevices.Checked Then allDevices.Checked = True Else BeginStep()
                                                 End Sub
        AddHandler allDevices.CheckedChanged, Sub()
                                                  updating = True
                                                  If allDevices.Checked AndAlso devices.Items.Count > 0 Then
                                                      devices.SelectedIndex = 0
                                                  ElseIf devices.SelectedIndex <= 0 AndAlso devices.Items.Count > 1 Then
                                                      devices.SelectedIndex = 1
                                                  End If
                                                  updating = False : BeginStep()
                                              End Sub
        AddHandler filter.SelectedIndexChanged, Sub() BeginStep()
        AddHandler pollTimer.Tick, Sub() Poll()
        AddHandler Shown, Sub() RefreshDevices()
        BeginStep()
    End Sub

    Public ReadOnly Property Bindings As IReadOnlyList(Of DrivingBinding)
        Get
            Return wizard.Bindings
        End Get
    End Property

    Public ReadOnly Property ListenAllDevices As Boolean
        Get
            Return allDevices.Checked
        End Get
    End Property

    Public ReadOnly Property Progress As DrivingWizard
        Get
            Return wizard
        End Get
    End Property

    Public ReadOnly Property HeadingText As String
        Get
            Return heading.Text
        End Get
    End Property

    Private Sub RefreshDevices()
        pollTimer.Stop() : input?.Dispose() : input = Nothing : updating = True
        devices.Items.Clear() : devices.Items.Add("All connected devices")
        Dim failure As String = Nothing
        inputFailure = Nothing
        Try
            input = New DrivingInput(libraryPath, Handle)
            For Each device In input.Devices
                devices.Items.Add(device)
            Next
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is DllNotFoundException OrElse TypeOf ex Is BadImageFormatException OrElse TypeOf ex Is EntryPointNotFoundException
            failure = ex.Message
        Finally
            devices.SelectedIndex = If(Not allDevices.Checked AndAlso devices.Items.Count > 1, 1, 0)
            updating = False : BeginStep() : pollTimer.Start()
        End Try
        If failure IsNot Nothing Then inputFailure = failure : status.Text = failure
    End Sub

    Private Sub BeginStep()
        captures.Clear() : active = Nothing : held = Keys.None : pendingKey = Nothing : releaseAt = -1
        If wizard.Done Then Return
        If wizard.Batches.Count > 1 Then
            For Each item As Control In New Control() {source, allDevices, devices, filter, refreshButton, status, captureButtons}
                item.Visible = Not wizard.Asking
            Next
            batchButtons.Visible = wizard.Asking
            batchLabel.Text = If(wizard.Asking, "Next: ", "") & wizard.Batch.Name & " — batch " & (wizard.BatchIndex + 1).ToString(CultureInfo.InvariantCulture) & " of " & wizard.Batches.Count.ToString(CultureInfo.InvariantCulture)
        End If
        If wizard.Asking Then
            heading.Text = wizard.Batch.Name.ToUpperInvariant() & "?"
            instruction.Text = "Bind " & wizard.Batch.Summary & " next (" & wizard.Batch.Actions.Length.ToString(CultureInfo.InvariantCulture) & " actions)? Skip batch keeps their current bindings. Finished batches are kept, even if you cancel a later one."
            bindBatch.Text = "Bind " & wizard.Batch.Name : bindBatch.Focus()
            Return
        End If
        Dim action = wizard.Action, count = wizard.Batch.Actions.Length
        heading.Text = DrivingControls.Label(action).ToUpperInvariant() & If(count > 1, "  (" & (wizard.Step + 1).ToString(CultureInfo.InvariantCulture) & "/" & count.ToString(CultureInfo.InvariantCulture) & ")", "")
        filter.Enabled = source.SelectedIndex = 0 : allDevices.Enabled = source.SelectedIndex = 0
        devices.Enabled = source.SelectedIndex = 0 AndAlso Not allDevices.Checked
        If source.SelectedIndex = 1 Then
            instruction.Text = "Press and release a key. Escape can be bound; use Cancel to leave."
        ElseIf action.StartsWith("Gear ", StringComparison.Ordinal) AndAlso action <> "Gear Up" AndAlso action <> "Gear Down" Then
            instruction.Text = "Leave the shifter in neutral, select this gear, then return to neutral. Skip gears your shifter doesn't have. A separate USB shifter works with all-device detection."
        Else
            instruction.Text = "Center the steering and release the pedals. Keep still for a moment, then move the input you want and return it to rest."
        End If
        status.Text = If(source.SelectedIndex = 1, "Ready", "Waiting for a stable rest…")
    End Sub

    Private Sub NextStep(binding As DrivingBinding)
        If wizard.Action Is Nothing Then Return
        wizard.Record(binding)
        If wizard.Done Then Finish() Else BeginStep()
    End Sub

    ' Finish, Cancel and the last batch all end here; finished batches are kept.
    Private Sub Finish()
        wizard.Finish()
        DialogResult = If(wizard.FinishedBatches > 0, DialogResult.OK, DialogResult.Cancel) : Close()
    End Sub

    Protected Overrides Function ProcessCmdKey(ByRef msg As Message, keyData As Keys) As Boolean
        Dim action = wizard.Action
        If source.SelectedIndex <> 1 OrElse action Is Nothing Then Return MyBase.ProcessCmdKey(msg, keyData)
        If held <> Keys.None Then Return True
        Dim key = keyData And Keys.KeyCode
        If key = Keys.Tab Then Return MyBase.ProcessCmdKey(msg, keyData)
        key = If(key = Keys.ShiftKey, Keys.LShiftKey, If(key = Keys.ControlKey, Keys.LControlKey, If(key = Keys.Menu, Keys.LMenu, key)))
        Dim native = DrivingControls.KeyInput(key)
        If native Is Nothing Then status.Text = "That key can't be bound. Try another." : Return True
        held = key : releaseAt = -1
        pendingKey = New DrivingBinding With {.Action = action, .Device = "Keyboard", .DeviceType = "keyboard", .DeviceId = "keyboard", .Input = native}
        status.Text = DrivingCapture.Description(pendingKey) & " — release to continue."
        Return True
    End Function

    Private Sub Poll()
        Dim action = wizard.Action
        If Not ContainsFocus OrElse action Is Nothing Then Return
        Dim now = Environment.TickCount64
        If source.SelectedIndex = 1 Then
            If held = Keys.None Then Return
            If GetAsyncKeyState(CInt(held)) < 0 Then releaseAt = -1 : Return
            If releaseAt < 0 Then releaseAt = now
            If now - releaseAt >= 160 Then NextStep(pendingKey)
            Return
        End If
        If input Is Nothing OrElse input.Devices.Count = 0 Then status.Text = If(inputFailure, "Connect a device and Refresh, or choose Keyboard.") : Return
        Dim chosen = If(allDevices.Checked, Nothing, TryCast(devices.SelectedItem, DrivingInput.Device))
        If Not allDevices.Checked AndAlso chosen Is Nothing Then status.Text = "Select a device, or detect inputs from all devices." : Return
        Dim ready = 0, axesReady = 0, connected = 0
        For Each device In input.Devices
            If chosen IsNot Nothing AndAlso chosen.Id <> device.Id Then Continue For
            Dim capture As DrivingCapture = Nothing
            If Not captures.TryGetValue(device.Id, capture) Then
                capture = New DrivingCapture(device, action) With {.AxesOnly = filter.SelectedIndex = 1, .ButtonsOnly = filter.SelectedIndex = 2}
                captures(device.Id) = capture
            End If
            Dim sample = input.Read(device)
            capture.Update(sample, now)
            If sample.Connected <> 0UI Then connected += 1
            If capture Is active AndAlso sample.Connected = 0UI Then BeginStep() : status.Text = "Device disconnected. Reconnect it and Refresh." : Return
            If capture.Ready Then ready += 1
            If capture.AxesReady Then axesReady += 1
        Next
        ' Every device is sampled before choosing, so a button press wins over pedal noise.
        active = DrivingCapture.ChooseActive(captures.Values, active)
        If active IsNot Nothing Then
            status.Text = DrivingCapture.Description(active.Detected) & " — release / return to rest."
            If active.Completed IsNot Nothing Then NextStep(active.Completed)
        ElseIf ready > 0 Then
            status.Text = If(filter.SelectedIndex = 0 AndAlso axesReady = 0, "Buttons and hats ready — keep axes still briefly.", "Ready — move an axis or press a button.")
        Else
            status.Text = If(connected > 0, "Waiting for a stable rest…", "Device disconnected. Reconnect it and Refresh.")
        End If
    End Sub

    Protected Overrides Sub OnDeactivate(e As EventArgs)
        MyBase.OnDeactivate(e)
        BeginStep()
    End Sub

    Protected Overrides Sub Dispose(disposing As Boolean)
        If disposing Then pollTimer.Dispose() : input?.Dispose()
        MyBase.Dispose(disposing)
    End Sub
End Class
