Imports System.Text

' The seat and HUD menu's wheel buttons (src/vr_menu.h: Bindable, BindableNames, FormatBindings, ParseBindings):
' wheel.txt in the launcher's data folder, a line per bound action, "name device button", with the wheel's DirectInput
' instance GUID as StringFromGUID2 writes it (driving_input.dll reports the same text). The game reads it when a
' session starts and writes it when the player saves the menu (its Wheel page); the Controls tab edits it between
' sessions, as GRIDAUTOSPORTVR's panel controls table does (launcher/PanelControls.cs, wheel column). A button holds one
' action; the keyboard keys and Xbox buttons are fixed (src/vr_menu_input.cpp) and only shown. Keep the names and
' limits identical to src/vr_menu.h.
Public NotInheritable Class SeatMenuWheel
    Public Const FileName As String = "wheel.txt"
    Public Const MaxButton As Integer = 127
    Private Const MaxDevice As Integer = 64
    Private Const MaxFileBytes As Integer = 16384

    ' src/vr_menu.h BindableNames, in its order.
    Public Shared ReadOnly Names As String() = {"open", "up", "down", "left", "right", "modifier", "page", "save", "cancel", "reset", "follow"}
    Public Shared ReadOnly Labels As String() = {"Open, save and close", "Up", "Down", "Left", "Right", "Hold to change (modifier)", "Next page", "Save", "Cancel", "Reset the page", "HUD follows the view"}
    ' src/vr_menu_input.cpp: the keyboard's keys and the Xbox controller's buttons for the same actions.
    Public Shared ReadOnly KeyboardKeys As String() = {"Tab", "Up", "Down", "Left", "Right", "Shift", "H", "Enter", "Esc", "Backspace", "F"}
    Public Shared ReadOnly XboxButtons As String() = {"Left-stick click", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "X", "Y", "A", "B", "View", "Right-stick click"}

    Private ReadOnly devices(Names.Length - 1) As String
    Private ReadOnly buttons(Names.Length - 1) As Integer

    Public Sub New()
        For i = 0 To Names.Length - 1
            devices(i) = "" : buttons(i) = -1
        Next
    End Sub

    Public Shared Function PathFor(context As InstallContext) As String
        Return Path.Combine(context.UserRoot, FileName)
    End Function

    Public ReadOnly Property Count As Integer
        Get
            Return Enumerable.Range(0, Names.Length).Count(Function(i) Bound(i))
        End Get
    End Property

    Public Function Bound(index As Integer) As Boolean
        Return buttons(index) >= 0 AndAlso devices(index) <> ""
    End Function

    Public Function Device(index As Integer) As String
        Return devices(index)
    End Function

    Public Function Button(index As Integer) As Integer
        Return buttons(index)
    End Function

    ' A wheel button the game can store: a DirectInput instance GUID ("{...}") and a button 0-127.
    Public Shared Function Valid(device As String, button As Integer) As Boolean
        Dim parsed As Guid
        Return device IsNot Nothing AndAlso device.Length = 38 AndAlso device.Length <= MaxDevice AndAlso Guid.TryParseExact(device, "B", parsed) AndAlso button >= 0 AndAlso button <= MaxButton
    End Function

    ' The action the button is bound to, or -1.
    Public Function ActionOf(device As String, button As Integer) As Integer
        For i = 0 To Names.Length - 1
            If Bound(i) AndAlso buttons(i) = button AndAlso String.Equals(devices(i), device, StringComparison.OrdinalIgnoreCase) Then Return i
        Next
        Return -1
    End Function

    ' Binds the button to the action and takes it off any other action, as the menu's Wheel page does.
    Public Sub Assign(index As Integer, device As String, button As Integer)
        If Not Valid(device, button) Then Throw New ArgumentException("Not a wheel button the menu can use.")
        Dim other = ActionOf(device, button)
        If other >= 0 Then Clear(other)
        devices(index) = device : buttons(index) = button
    End Sub

    Public Sub Clear(index As Integer)
        devices(index) = "" : buttons(index) = -1
    End Sub

    ' The instance GUIDs with a bound button.
    Public Function DeviceIds() As IEnumerable(Of String)
        Return Enumerable.Range(0, Names.Length).Where(Function(i) Bound(i)).Select(Function(i) devices(i)).Distinct(StringComparer.OrdinalIgnoreCase).ToList()
    End Function

    ' A wheel Windows re-registered (ControllerCheck): its buttons move to its new instance GUID. True when any moved.
    Public Function Retarget(oldId As String, newId As String) As Boolean
        If Not Valid(newId, 0) Then Return False
        Dim changed = False
        For i = 0 To Names.Length - 1
            If Bound(i) AndAlso String.Equals(devices(i), oldId, StringComparison.OrdinalIgnoreCase) Then devices(i) = newId : changed = True
        Next
        Return changed
    End Function

    Public Function SameAs(other As SeatMenuWheel) As Boolean
        Return other IsNot Nothing AndAlso Format() = other.Format()
    End Function

    Public Function Copy() As SeatMenuWheel
        Return Parse(Format())
    End Function

    ' src/vr_menu.h ParseBindings: unknown lines and malformed values are skipped, the rest kept.
    Public Shared Function Parse(text As String) As SeatMenuWheel
        Dim result As New SeatMenuWheel()
        For Each raw In If(text, "").Split(ControlChars.Lf)
            Dim line = raw.TrimEnd(ControlChars.Cr, " "c)
            Dim first = line.IndexOf(" "c), last = line.LastIndexOf(" "c)
            If first < 0 OrElse last = first Then Continue For
            Dim name = line.Substring(0, first), device = line.Substring(first + 1, last - first - 1), number = line.Substring(last + 1)
            Dim value As Integer
            If Not Integer.TryParse(number, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, value) OrElse value > MaxButton OrElse device = "" OrElse device.Length > MaxDevice Then Continue For
            Dim index = Array.IndexOf(Names, name)
            If index >= 0 Then result.devices(index) = device : result.buttons(index) = value
        Next
        Return result
    End Function

    ' src/vr_menu.h FormatBindings: a line for each bound action, in the menu's order.
    Public Function Format() As String
        Dim text As New StringBuilder()
        For i = 0 To Names.Length - 1
            If Bound(i) Then text.Append(Names(i)).Append(" "c).Append(devices(i)).Append(" "c).Append(buttons(i).ToString(Globalization.CultureInfo.InvariantCulture)).Append(ControlChars.Lf)
        Next
        Return text.ToString()
    End Function

    ' The file as the game last saved it; empty when there is none, or it is unreadable or too large.
    Public Shared Function Load(context As InstallContext) As SeatMenuWheel
        Dim file = PathFor(context)
        SafeFiles.NoLinks(file)
        If Not IO.File.Exists(file) OrElse New FileInfo(file).Length > MaxFileBytes Then Return New SeatMenuWheel()
        Return Parse(IO.File.ReadAllText(file, Encoding.UTF8))
    End Function

    ' Writes the bindings for the next session; no bindings leaves an empty file, as the game's own save does.
    Public Sub Save(context As InstallContext)
        SafeFiles.WriteAtomic(PathFor(context), Encoding.ASCII.GetBytes(Format()))
    End Sub

    ' "Button 5 on Logitech G29"; names: DirectInput instance GUID to the device's name, where the launcher has seen it.
    Public Function Describe(index As Integer, names As IReadOnlyDictionary(Of String, String)) As String
        If Not Bound(index) Then Return "None"
        Return ButtonLabel(devices(index), buttons(index), names)
    End Function

    Public Shared Function ButtonLabel(device As String, button As Integer, names As IReadOnlyDictionary(Of String, String)) As String
        Dim name As String = Nothing
        Dim known = names IsNot Nothing AndAlso names.TryGetValue(device, name) AndAlso Not String.IsNullOrWhiteSpace(name)
        Return "Button " & button.ToString(Globalization.CultureInfo.InvariantCulture) & If(known, " on " & name, " on a wheel bound in the headset")
    End Function
End Class
