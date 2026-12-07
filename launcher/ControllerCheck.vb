Imports System.Windows.Forms

' Before Launch and Launch VR: bound wheels must be the connected ones. From GRID2VR launcher/MainForm.cs
' CheckDrivingDevices, MissingDevicesPage and launcher/DrivingControls.cs ResolveDevices (c566152, the rule from
' 9f1715a), with GRID Autosport VR's recenter and flat-screen buttons (launcher/MainForm.cs, 6a9df9c).
' F1 2020's presets follow a DirectInput device's product (SessionPresets.vb), so a wheel Windows re-registered (a
' driver or G HUB update, another USB port, a reinstall) still drives, but the launcher's instance GUID is stale: the
' Driving controls window shows its bindings as not connected, and the recenter and Toggle VR buttons and the seat
' menu's wheel buttons (wheel.txt), which the session finds by instance GUID, stop working. A bound device that is not
' connected moves to the one connected, otherwise unbound device of the same product. Anything else is named before the
' game starts without it: an unplugged wheel, two of the same product, or a wheel switched to another compatibility
' mode (another product to F1 2020, so its bindings would do nothing). Keyboard and Xbox bindings are left alone.
Public NotInheritable Class ControllerCheck
    Private Sub New()
    End Sub

    ' A DirectInput device: instance GUID, product GUID (F1 2020's typeid) and name.
    Public Structure Device
        Public Id As String
        Public Product As String
        Public Name As String

        Public Sub New(id As String, product As String, name As String)
            Me.Id = id : Me.Product = product : Me.Name = name
        End Sub
    End Structure

    Public NotInheritable Class Result
        ' The stale instance GUID, and the connected device that took its place.
        Public ReadOnly Property Moves As New Dictionary(Of String, Device)(StringComparer.OrdinalIgnoreCase)
        ' The names of bound devices that are not connected and could not be followed.
        Public ReadOnly Property Missing As New List(Of String)
    End Class

    Private Shared Function Direct(item As Device) As Boolean
        Dim parsed As Guid
        Return item.Id IsNot Nothing AndAlso item.Id.Length = 38 AndAlso Guid.TryParseExact(item.Id, "B", parsed) AndAlso
               item.Product IsNot Nothing AndAlso item.Product.Length = 38 AndAlso Guid.TryParseExact(item.Product, "B", parsed)
    End Function

    ' bound: the DirectInput devices with bindings; otherIds: instance GUIDs used elsewhere (the seat menu's wheel.txt),
    ' never taken over by another device.
    Public Shared Function Resolve(bound As IEnumerable(Of Device), connected As IReadOnlyList(Of Device), Optional otherIds As IEnumerable(Of String) = Nothing) As Result
        Dim result As New Result
        Dim devices = bound.Where(AddressOf Direct).ToList()
        Dim stored As New HashSet(Of String)(devices.Select(Function(d) d.Id), StringComparer.OrdinalIgnoreCase)
        If otherIds IsNot Nothing Then stored.UnionWith(otherIds.Where(Function(id) Not String.IsNullOrEmpty(id)))
        Dim present = Function(item As Device) connected.Any(Function(c) String.Equals(c.Id, item.Id, StringComparison.OrdinalIgnoreCase) AndAlso String.Equals(c.Product, item.Product, StringComparison.OrdinalIgnoreCase))
        For Each product In devices.Where(Function(d) Not present(d)).GroupBy(Function(d) d.Product, StringComparer.OrdinalIgnoreCase)
            Dim lost = product.Select(Function(d) d.Id).Distinct(StringComparer.OrdinalIgnoreCase).ToList()
            Dim free = connected.Where(Function(c) String.Equals(c.Product, product.Key, StringComparison.OrdinalIgnoreCase) AndAlso Not stored.Contains(c.Id)).ToList()
            If lost.Count = 1 AndAlso free.Count = 1 Then
                result.Moves(lost(0)) = free(0)
            Else
                result.Missing.AddRange(product.GroupBy(Function(d) d.Id, StringComparer.OrdinalIgnoreCase).Select(Function(g) If(String.IsNullOrWhiteSpace(g.First().Name), g.Key, g.First().Name)))
            End If
        Next
        Return result
    End Function

    ' The driving bindings on DirectInput devices.
    Public Shared Function Bound(driving As DrivingControls) As IEnumerable(Of Device)
        If driving Is Nothing Then Return Array.Empty(Of Device)()
        Return driving.Bindings.Where(Function(b) Not b.Keyboard AndAlso b.DeviceType <> "xinput_pad").Select(Function(b) New Device(b.DeviceId, b.DeviceType, b.Device))
    End Function

    ' A controller button binding (recenter, Toggle VR) on a DirectInput device, or nothing.
    Public Shared Function Bound(button As RecenterDeviceBinding) As IEnumerable(Of Device)
        If button Is Nothing OrElse button.Xbox Then Return Array.Empty(Of Device)()
        Return {New Device(button.DeviceId, button.Product, button.DeviceName)}
    End Function

    ' Moves the driving bindings of stale devices; True when any changed.
    Public Shared Function Apply(driving As DrivingControls, moves As IReadOnlyDictionary(Of String, Device)) As Boolean
        Dim changed = False
        For Each binding In driving.Bindings
            Dim target As Device
            If binding.Keyboard OrElse binding.DeviceType = "xinput_pad" OrElse Not moves.TryGetValue(binding.DeviceId, target) Then Continue For
            binding.DeviceId = target.Id : binding.Device = target.Name : changed = True
        Next
        Return changed
    End Function

    ' The button moved to the new device, or the same binding when it doesn't move.
    Public Shared Function Apply(button As RecenterDeviceBinding, moves As IReadOnlyDictionary(Of String, Device)) As RecenterDeviceBinding
        Dim target As Device
        If button Is Nothing OrElse button.Xbox OrElse Not moves.TryGetValue(button.DeviceId, target) Then Return button
        Return New RecenterDeviceBinding With {.DeviceId = target.Id, .DeviceName = target.Name, .Product = target.Product, .Input = button.Input}
    End Function

    ' The connected DirectInput devices, or Nothing when controllers can't be read (the check is then skipped). Tests
    ' replace it.
    Public Shared Property ListDevices As Func(Of InstallContext, IntPtr, IReadOnlyList(Of Device)) =
        Function(context, window)
            Try
                Using input As New DrivingInput(DrivingInput.LibraryPath(context), window)
                    Return input.Devices.Where(Function(d) Not d.Xbox).Select(Function(d) New Device(d.Id, d.Product, d.Name)).ToList()
                End Using
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is DllNotFoundException OrElse TypeOf ex Is EntryPointNotFoundException OrElse TypeOf ex Is BadImageFormatException
                Return Nothing
            End Try
        End Function

    ' Asks whether to launch without the named controllers: (launch, don't ask again). Tests replace it.
    Public Shared Property Ask As Func(Of IWin32Window, IReadOnlyList(Of String), (Launch As Boolean, DontAsk As Boolean)) =
        Function(owner, names)
            Dim page = MissingPage(names)
            Dim answer = TaskDialog.ShowDialog(owner, page)
            Return (answer Is page.Buttons(0), page.Verification.Checked)
        End Function

    ' Named buttons: launching without the controller, or stopping to connect it. Don't ask again is kept only with
    ' Launch anyway; a cancelled launch asks again next time (GRID2VR's MissingDevicesPage).
    Public Shared Function MissingPage(names As IReadOnlyList(Of String)) As TaskDialogPage
        Dim one = names.Count = 1
        Dim cancel As New TaskDialogButton("Cancel launch")
        Dim page As New TaskDialogPage With {
            .Caption = "Controllers",
            .Heading = If(one, "A bound controller is not connected", "Bound controllers are not connected"),
            .Text = "Not connected: " & String.Join(", ", names) & "." & Environment.NewLine & Environment.NewLine &
                    If(one, "If you launch anyway, its bindings, force feedback and buttons will not work in this session. To use it, cancel, connect it, then launch again.",
                            "If you launch anyway, their bindings, force feedback and buttons will not work in this session. To use them, cancel, connect them, then launch again.") &
                    " A wheel switched to another compatibility mode counts as another controller: switch it back, or bind it again in Driving controls.",
            .Icon = TaskDialogIcon.Warning,
            .Verification = New TaskDialogVerificationCheckBox("Don't ask again")}
        page.Buttons.Add(New TaskDialogButton("Launch anyway"))
        page.Buttons.Add(cancel)
        page.DefaultButton = cancel
        Return page
    End Function
End Class
