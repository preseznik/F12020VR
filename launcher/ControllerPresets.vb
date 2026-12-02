Imports System.Text.RegularExpressions

' F1 2020's own controller presets, read only: each file in the game's actionmaps folder starts with
' <Device name="logitech_g29" typeid="{C24F046D-0000-0000-0000-504944564944}" ...>, where typeid is the DirectInput
' product GUID F1 2020 knows the wheel or pedal set by ("{PIDVID-0000-0000-0000-504944564944}"), or xinput_pad,
' ps4_pad_for_win, keyboard. driving_input.dll reports the same product GUID (StringFromGUID2 of guidProduct), so the
' Live input window can say whether F1 2020 has a preset of its own for a connected device. F12020VR never changes
' these files: F1 2020's own Controls menu binds and calibrates every device (docs/research/controls.md).
Public NotInheritable Class ControllerPresets
    Private Const MaxFiles As Integer = 512
    Private Const MaxFileBytes As Long = 1024 * 1024
    Private Shared ReadOnly DeviceTag As New Regex("<Device\s+name=""(?<name>[^""<>]{1,64})""\s+typeid=""(?<type>[^""<>]{1,64})""", RegexOptions.CultureInvariant)
    Private ReadOnly byType As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)

    Public Shared Function Folder(context As InstallContext) As String
        Return Path.Combine(context.GameRoot, "actionmaps")
    End Function

    ' The presets in the game's actionmaps folder; none when it can't be read.
    Public Shared Function Load(context As InstallContext) As ControllerPresets
        Dim result As New ControllerPresets()
        Try
            Dim directory = Folder(context)
            SafeFiles.NoLinks(directory)
            If Not IO.Directory.Exists(directory) Then Return result
            For Each file In IO.Directory.EnumerateFiles(directory, "*.xml").OrderBy(Function(f) f, StringComparer.OrdinalIgnoreCase).Take(MaxFiles)
                If New FileInfo(file).Length > MaxFileBytes Then Continue For
                result.Add(Path.GetFileNameWithoutExtension(file), IO.File.ReadAllText(file))
            Next
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' Only the Live input window's preset line depends on it.
        End Try
        Return result
    End Function

    ' One preset file: the first <Device> tag's typeid names the device; the first file wins on a repeated typeid.
    Public Sub Add(fileName As String, text As String)
        Dim tag = DeviceTag.Match(If(text, ""))
        If Not tag.Success OrElse byType.ContainsKey(tag.Groups("type").Value) Then Return
        byType.Add(tag.Groups("type").Value, fileName)
    End Sub

    Public ReadOnly Property Count As Integer
        Get
            Return byType.Count
        End Get
    End Property

    ' The preset file (without .xml) F1 2020 has for this device, or "" when it has none.
    Public Function PresetFor(device As DrivingInput.Device) As String
        If device Is Nothing OrElse String.IsNullOrEmpty(device.Product) Then Return ""
        Dim file As String = Nothing
        Return If(byType.TryGetValue(device.Product, file), file, "")
    End Function

    ' The Live input window's line for a device.
    Public Function Describe(device As DrivingInput.Device) As String
        If byType.Count = 0 Then Return "F1 2020's presets could not be read."
        Dim preset = PresetFor(device)
        Return If(preset = "", "F1 2020 has no preset of its own for this device.", "F1 2020 preset: " & preset & ".")
    End Function
End Class
