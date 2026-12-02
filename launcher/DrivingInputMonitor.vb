Imports System.Drawing
Imports System.Windows.Forms

' Shows every connected wheel, pedal set, shifter and controller as Windows reports it,
' and tests rumble / force feedback. It assigns nothing and changes no game or Windows
' setting. Raw axis values are before any calibration. From DIRT3VR launcher/DrivingInputMonitor.vb (8b14acf),
' ported from GRID2VR; F12020VR adds each device's F1 2020 preset (ControllerPresets) and remembers the names of the
' devices it saw (Seen), for the Controls tab's wheel button labels.
Public NotInheritable Class DrivingInputMonitor
    Inherits LauncherForm

    Private ReadOnly libraryPath As String
    Private ReadOnly presets As ControllerPresets
    Private ReadOnly status As New Label With {.Name = "LiveInputStatus", .AutoSize = True, .Dock = DockStyle.Fill, .UseMnemonic = False}
    Private ReadOnly devicePanel As New TableLayoutPanel With {.Name = "LiveInputDevices", .AutoSize = True, .Dock = DockStyle.Top, .ColumnCount = 1}
    Private ReadOnly views As New List(Of DeviceView)
    Private ReadOnly pollTimer As New Timer With {.Interval = 50}
    Private ReadOnly feedbackTimer As New Timer With {.Interval = 1000}
    Private ReadOnly feedbackNote As New Label With {.Name = "LiveInputFeedback", .AutoSize = True, .MaximumSize = New Size(560, 0), .Margin = New Padding(12, 8, 0, 0), .UseMnemonic = False}
    Private input As DrivingInput
    Private playing As DrivingInput.Device
    Private ReadOnly scroller As New Panel With {.Name = "LiveInputScroller", .Dock = DockStyle.Fill, .AutoScroll = True, .Margin = New Padding(0, 10, 0, 10)}
    Private fitted As Boolean

    Public Sub New(libraryPath As String, Optional presets As ControllerPresets = Nothing)
        Me.libraryPath = libraryPath : Me.presets = presets
        Text = "F12020VR — Live input and force feedback" : ClientSize = New Size(900, 720) : MinimumSize = New Size(660, 440)
        StartPosition = FormStartPosition.CenterParent : AutoScaleMode = AutoScaleMode.Dpi
        Dim layout As New TableLayoutPanel With {.Dock = DockStyle.Fill, .Padding = New Padding(16), .ColumnCount = 1, .RowCount = 4}
        layout.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100))
        layout.RowStyles.Add(New RowStyle(SizeType.AutoSize)) : layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.RowStyles.Add(New RowStyle(SizeType.Percent, 100)) : layout.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        layout.Controls.Add(New Label With {.Text = "Move your wheel, pedals, shifter or controller to see what Windows reports. Axis values are before calibration, so a released pedal may read −100% or +100%. Nothing here changes F1 2020's controls. Refresh after connecting a device.", .AutoSize = True, .MaximumSize = New Size(820, 0), .Margin = New Padding(0, 0, 0, 10), .UseMnemonic = False}, 0, 0)
        layout.Controls.Add(status, 0, 1)
        devicePanel.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100)) : scroller.Controls.Add(devicePanel) : layout.Controls.Add(scroller, 0, 2)
        Dim buttons As New FlowLayoutPanel With {.AutoSize = True, .Dock = DockStyle.Fill}
        Dim refresh As New Button With {.Name = "LiveInputRefresh", .Text = "Refresh devices", .AutoSize = True}
        AddHandler refresh.Click, Sub() RefreshDevices()
        Dim closeButton As New Button With {.Name = "LiveInputClose", .Text = "Close", .AutoSize = True, .DialogResult = DialogResult.OK}
        CancelButton = closeButton
        buttons.Controls.AddRange({refresh, closeButton, feedbackNote}) : layout.Controls.Add(buttons, 0, 3) : Controls.Add(layout)
        AddHandler pollTimer.Tick, Sub() Poll()
        AddHandler feedbackTimer.Tick, Sub() StopFeedback()
        AddHandler Shown, Sub()
                              RefreshDevices()
                              FitToContent()
                          End Sub
    End Sub

    ' Opens tall enough to show every device without scrolling, within the screen's working area, at any
    ' display scaling (#2a6e6f28: at 150% the fixed size cut off Test rumble). Only once, so a size the
    ' player chooses afterwards stays.
    ' again: fit once more (the tests, after showing their devices).
    Public Sub FitToContent(Optional again As Boolean = False)
        If fitted AndAlso Not again Then Return
        fitted = True
        PerformLayout()
        Dim area = Screen.FromControl(Me).WorkingArea
        Dim frameWidth = Width - ClientSize.Width, frameHeight = Height - ClientSize.Height
        Dim others = ClientSize.Height - scroller.ClientSize.Height
        Dim wanted = others + devicePanel.PreferredSize.Height + Px(Me, 8)
        Dim fittedWidth = Math.Min(Math.Max(ClientSize.Width, Px(Me, 900)), area.Width - frameWidth)
        Dim fittedHeight = Math.Min(Math.Max(wanted, Px(Me, 440)), area.Height - frameHeight)
        ClientSize = New Size(fittedWidth, fittedHeight)
        Left = Math.Clamp(Left, area.Left, Math.Max(area.Left, area.Right - Me.Width))
        Top = Math.Clamp(Top, area.Top, Math.Max(area.Top, area.Bottom - Me.Height))
    End Sub

    ' Whether every device, down to its feedback test, is visible without scrolling (for the tests).
    Public ReadOnly Property ShowsEverything As Boolean
        Get
            Return Not scroller.VerticalScroll.Visible AndAlso views.All(Function(view) view.Test.Bottom > 0 AndAlso
                scroller.RectangleToClient(view.Test.RectangleToScreen(view.Test.ClientRectangle)).Bottom <= scroller.ClientSize.Height)
        End Get
    End Property

    ' The DirectInput devices shown, instance GUID to name.
    Public ReadOnly Property Seen As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)

    ' The F1 2020 preset line of each device shown (for the tests).
    Public ReadOnly Property PresetLines As IReadOnlyList(Of String)
        Get
            Return views.Select(Function(v) v.Preset.Text).ToArray()
        End Get
    End Property

    Public ReadOnly Property DeviceCount As Integer
        Get
            Return views.Count
        End Get
    End Property

    Private Sub TestFeedback(device As DrivingInput.Device)
        If input Is Nothing Then Return
        StopFeedback()
        Dim result = input.PlayFeedback(device, 1000)
        Dim failure = 0, failedStep = If(result < 0, input.FeedbackFailure(failure), 0UI)
        feedbackNote.Text = DrivingInput.FeedbackMessage(device, result, failedStep, failure, input.FeedbackShapeResults())
        If result = DrivingInput.FeedbackStarted Then playing = device : feedbackTimer.Start()
    End Sub

    Private Sub StopFeedback()
        feedbackTimer.Stop()
        If playing IsNot Nothing AndAlso input IsNot Nothing Then input.PlayFeedback(playing, 0)
        playing = Nothing
    End Sub

    Public Sub RefreshDevices()
        StopFeedback() : pollTimer.Stop()
        input?.Dispose() : input = Nothing : views.Clear()
        devicePanel.SuspendLayout()
        Try
            Do While devicePanel.Controls.Count > 0
                Dim control = devicePanel.Controls(0)
                devicePanel.Controls.RemoveAt(0) : control.Dispose()
            Loop
            devicePanel.RowStyles.Clear() : devicePanel.RowCount = 0
            input = New DrivingInput(libraryPath, Handle)
            AddViews(input.Devices, input.FeedbackAvailable)
            Poll() : pollTimer.Start()
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is DllNotFoundException OrElse TypeOf ex Is BadImageFormatException OrElse TypeOf ex Is EntryPointNotFoundException
            input?.Dispose() : input = Nothing
            status.Text = ex.Message
        Finally
            devicePanel.ResumeLayout(True)
        End Try
    End Sub

    Private Sub AddViews(devices As IEnumerable(Of DrivingInput.Device), feedback As Boolean)
        For Each device In devices
            Dim view As New DeviceView(device, DeviceDpi, presets?.Describe(device))
            If Not device.Xbox Then _Seen(device.Id) = device.Name
            views.Add(view) : AddRow(view.Panel)
            view.Test.Enabled = feedback
            Dim target = view.Device
            AddHandler view.Test.Click, Sub() TestFeedback(target)
        Next
        LauncherAppearance.Apply(devicePanel)
    End Sub

    ' The tests' devices, without the controller reader (none is connected under test).
    Public Sub ShowDevices(devices As IEnumerable(Of DrivingInput.Device))
        RefreshDevices()
        pollTimer.Stop() : input?.Dispose() : input = Nothing
        devicePanel.SuspendLayout()
        Try
            AddViews(devices, False)
            For Each view In views
                view.Update(DrivingInput.Sample.Empty())
            Next
        Finally
            devicePanel.ResumeLayout(True)
        End Try
    End Sub

    Private Sub AddRow(control As Control)
        devicePanel.RowStyles.Add(New RowStyle(SizeType.AutoSize))
        devicePanel.Controls.Add(control, 0, devicePanel.RowCount)
        devicePanel.RowCount += 1
    End Sub

    Private Sub Poll()
        If input Is Nothing Then Return
        Dim connected = 0
        For Each view In views
            Dim value = input.Read(view.Device)
            view.Update(value)
            If value.Connected <> 0UI Then connected += 1
        Next
        status.Text = If(views.Count = 0, "No controllers detected. Connect a device, then refresh.", "Live — " & connected & " of " & views.Count & " detected devices connected")
    End Sub

    Protected Overrides Sub OnDeactivate(e As EventArgs)
        StopFeedback() : pollTimer.Stop()
        If input IsNot Nothing Then status.Text = "Paused while this window is inactive."
        MyBase.OnDeactivate(e)
    End Sub

    Protected Overrides Sub OnActivated(e As EventArgs)
        MyBase.OnActivated(e)
        If input IsNot Nothing Then Poll() : pollTimer.Start()
    End Sub

    Protected Overrides Sub Dispose(disposing As Boolean)
        If disposing Then
            StopFeedback() : pollTimer.Dispose() : feedbackTimer.Dispose()
            input?.Dispose() : input = Nothing
        End If
        MyBase.Dispose(disposing)
    End Sub

    Private NotInheritable Class DeviceView
        Public ReadOnly Property Device As DrivingInput.Device
        Public ReadOnly Property Panel As GroupBox
        Public ReadOnly Property Test As Button
        Public ReadOnly Property Preset As New Label With {.AutoSize = True, .UseMnemonic = False}
        Private ReadOnly connection As New Label With {.AutoSize = True, .UseMnemonic = False}
        Private ReadOnly buttonsLabel As New Label With {.AutoSize = True}
        Private ReadOnly hatsLabel As New Label With {.AutoSize = True}
        Private ReadOnly values(7) As Label
        Private ReadOnly bars(7) As AxisMeter

        ' dpi: the window's, so the rows built after it opens scale with the display like the text does.
        ' preset: the device's F1 2020 preset line, if known.
        Public Sub New(device As DrivingInput.Device, dpi As Integer, Optional preset As String = Nothing)
            Me.Device = device
            Dim px = Function(value As Integer) CInt(Math.Round(value * Math.Max(96, dpi) / 96.0))
            buttonsLabel.MaximumSize = New Size(px(560), 0)
            Panel = New GroupBox With {.Text = device.Name, .AutoSize = True, .AutoSizeMode = AutoSizeMode.GrowAndShrink, .Dock = DockStyle.Top, .Padding = New Padding(px(10), px(22), px(10), px(10)), .Margin = New Padding(0, 0, 0, px(12))}
            Dim grid As New TableLayoutPanel With {.AutoSize = True, .Dock = DockStyle.Top, .ColumnCount = 3}
            grid.ColumnStyles.Add(New ColumnStyle(SizeType.Absolute, px(170))) : grid.ColumnStyles.Add(New ColumnStyle(SizeType.Percent, 100)) : grid.ColumnStyles.Add(New ColumnStyle(SizeType.Absolute, px(100)))
            connection.Text = device.Id : grid.Controls.Add(connection, 0, 0) : grid.SetColumnSpan(connection, 3)

            Dim names = If(device.Xbox, {"Left stick X", "Left stick Y", "Right stick X", "Right stick Y", "Left trigger", "Right trigger", "—", "—"},
                                        {"X axis", "Y axis", "Z axis", "X rotation", "Y rotation", "Z rotation", "Slider 0", "Slider 1"})
            For i = 0 To 7
                ' An Xbox pad has six axes; its last two rows would only ever show "—".
                Dim shown = Not (device.Xbox AndAlso i >= 6)
                grid.Controls.Add(New Label With {.Text = names(i), .AutoSize = True, .Anchor = AnchorStyles.Left, .Visible = shown}, 0, i + 1)
                bars(i) = New AxisMeter(device.Xbox AndAlso i >= 4) With {.Dock = DockStyle.Fill, .Height = px(18), .Margin = New Padding(px(3), px(6), px(3), px(6)), .Visible = shown}
                grid.Controls.Add(bars(i), 1, i + 1)
                values(i) = New Label With {.Text = "—", .AutoSize = True, .Anchor = AnchorStyles.Right, .Visible = shown}
                grid.Controls.Add(values(i), 2, i + 1)
            Next
            grid.Controls.Add(New Label With {.Text = If(device.Xbox, "Buttons", "Buttons (from 0)"), .AutoSize = True, .Anchor = AnchorStyles.Left}, 0, 9)
            grid.Controls.Add(buttonsLabel, 1, 9) : grid.SetColumnSpan(buttonsLabel, 2)
            grid.Controls.Add(New Label With {.Text = "Hats (from 0)", .AutoSize = True, .Anchor = AnchorStyles.Left}, 0, 10)
            grid.Controls.Add(hatsLabel, 1, 10) : grid.SetColumnSpan(hatsLabel, 2)
            Test = New Button With {.Name = "LiveInputFeedbackTest", .Text = If(device.Xbox, "Test rumble", "Test force feedback"), .AutoSize = True, .Anchor = AnchorStyles.Left, .Margin = New Padding(px(3), px(8), px(3), px(3))}
            ' F1 2020's own preset for the device, above the test button.
            Me.Preset.Text = If(preset, "") : Me.Preset.Visible = Not String.IsNullOrEmpty(preset)
            Me.Preset.Margin = New Padding(px(3), px(8), px(3), px(0))
            grid.Controls.Add(Me.Preset, 0, 11) : grid.SetColumnSpan(Me.Preset, 3)
            grid.Controls.Add(Test, 0, 12) : grid.SetColumnSpan(Test, 3)
            Panel.Controls.Add(grid)
        End Sub

        Public Sub Update(value As DrivingInput.Sample)
            connection.Text = If(value.Connected <> 0UI, "Connected · ", "Disconnected · ") & Device.Id
            For i = 0 To 7
                Dim available = value.Connected <> 0UI AndAlso (value.Axes And (1UI << i)) <> 0UI AndAlso Single.IsFinite(value.Values(i))
                bars(i).Enabled = available
                If Not available Then
                    bars(i).SetValue(0) : values(i).Text = "—"
                    Continue For
                End If
                Dim reading = Math.Clamp(value.Values(i), -1.0F, 1.0F)
                bars(i).SetValue(reading)
                values(i).Text = reading.ToString("+0.0%;−0.0%;0.0%", Globalization.CultureInfo.InvariantCulture)
            Next
            buttonsLabel.Text = DrivingInput.ButtonsText(Device, value)
            hatsLabel.Text = If(Device.Xbox, "Shown under buttons", DrivingInput.HatsText(value))
        End Sub
    End Class

    ' Native progress bars animate toward their target and lag a wheel's live position,
    ' so paint the current sample directly, with a neutral marker.
    Private NotInheritable Class AxisMeter
        Inherits Control
        Private ReadOnly positive As Boolean
        Private reading As Single

        Public Sub New(positive As Boolean)
            Me.positive = positive
            DoubleBuffered = True
        End Sub

        Public Sub SetValue(sample As Single)
            If reading = sample Then Return
            reading = sample : Invalidate()
        End Sub

        Protected Overrides Sub OnPaint(e As PaintEventArgs)
            MyBase.OnPaint(e)
            Dim bounds As New Rectangle(0, 0, Math.Max(0, Width - 1), Math.Max(0, Height - 1))
            If bounds.Width < 2 OrElse bounds.Height < 2 Then Return
            Dim styled = LauncherAppearance.Modern AndAlso Not SystemInformation.HighContrast
            Using background As New SolidBrush(If(styled, LauncherAppearance.Cell, SystemColors.ControlLight)), edge As New Pen(If(styled, LauncherAppearance.Line, SystemColors.ControlDark))
                e.Graphics.FillRectangle(background, bounds) : e.Graphics.DrawRectangle(edge, bounds)
                Dim origin = If(positive, 1, bounds.Width \ 2)
                If Not positive Then e.Graphics.DrawLine(edge, origin, 1, origin, bounds.Height - 1)
                If Not Enabled Then Return
                Dim position = CInt(Math.Round(If(positive, Math.Max(0F, reading), (reading + 1.0F) / 2.0F) * (bounds.Width - 2))) + 1
                Using fill As New SolidBrush(If(styled, LauncherAppearance.Accent, SystemColors.Highlight))
                    e.Graphics.FillRectangle(fill, Math.Min(origin, position), 2, Math.Max(1, Math.Abs(position - origin)), Math.Max(1, bounds.Height - 3))
                End Using
            End Using
        End Sub
    End Class
End Class
