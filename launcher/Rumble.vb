Imports System.Xml

' Controller rumble (ProJict 782d9df5; the renderer side is src/rumble.h), from DIRT3VR 6aaa92b launcher/Rumble.vb
' (RumbleLaunch, itself GRID Autosport VR 0.2.16's): F1 2020's own Xbox controller rumble made stronger, and engine and
' braking rumble made from F1 2020's UDP telemetry. The proxy gets F12020VR_RUMBLE=PERCENT when the strength isn't the
' game's own and F12020VR_RUMBLE_FX=ENGINE,BRAKE,PORT,MODE when engine or braking rumble has telemetry to come from.
'
' The telemetry comes from the player's <motion><udp> element in hardware_settings_config.xml as it is before the
' session (docs/research/controller-rumble.md):
' - off: session. The session turns it on to 127.0.0.1:SessionPort, format 2020, 60 packets a second, no broadcast
'   (SessionChanges, journaled and restored with the rest of the file like every session change); the proxy keeps the
'   packets on this PC. In VR and on the monitor alike: both are sessions with the proxy.
' - on with format 2020: own. The file stays as it is; the proxy reads each packet on that port and passes it on
'   (SimHub, dashboards and motion rigs keep working).
' - on with another format, or no single <motion><udp> element: no engine or braking rumble; the session log says why.
'   F1 2020's D-BOX output (<motion><dbox>) is its own and is left as it is.
Public Module RumbleLaunch
    ' Free and fixed, and not 20777, F1 2020's default telemetry port that SimHub and dashboards listen on.
    Public Const SessionPort As Integer = 20799
    Public Const StrengthVariable As String = "F12020VR_RUMBLE"
    Public Const TelemetryVariable As String = "F12020VR_RUMBLE_FX"
    Public Const UdpElement As String = "motion/udp"
    ' The session's <udp>: on, to 127.0.0.1:SessionPort, format 2020, 60 packets a second, no broadcast.
    Public ReadOnly SessionUdp As (Name As String, Value As String)() = {("enabled", "true"), ("broadcast", "false"), ("ip", "127.0.0.1"),
        ("port", SessionPort.ToString(Globalization.CultureInfo.InvariantCulture)), ("sendRate", "60"), ("format", "2020")}

    ' Where engine and braking rumble get the telemetry: Mode "session" or "own" with its port, or "" with a Note.
    Public Class TelemetryPlan
        Public Property Mode As String = ""
        Public Property Port As Integer
        Public Property Note As String = ""
        Public ReadOnly Property Staged As Boolean
            Get
                Return Mode = "session"
            End Get
        End Property
    End Class

    ' Whether rumble needs the proxy: a strength other than the game's, or engine or braking rumble.
    Public Function Wanted(settings As LauncherSettings) As Boolean
        Return settings.RumbleStrength <> 100 OrElse Effects(settings)
    End Function

    Public Function Effects(settings As LauncherSettings) As Boolean
        Return settings.RumbleEngine > 0 OrElse settings.RumbleBraking > 0
    End Function

    ' The player's graphics file, or Nothing when it's missing or unreadable.
    Public Function ReadGraphics(context As InstallContext) As Byte()
        Try
            SafeFiles.NoLinks(context.GraphicsPath)
            Return If(File.Exists(context.GraphicsPath), File.ReadAllBytes(context.GraphicsPath), Nothing)
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            Return Nothing
        End Try
    End Function

    Public Function Plan(graphics As Byte(), settings As LauncherSettings) As TelemetryPlan
        If Not Effects(settings) Then Return New TelemetryPlan
        Dim document As XmlDocument = Nothing
        Try
            If graphics IsNot Nothing AndAlso graphics.Length <= 10 * 1024 * 1024 Then document = GraphicsXml.Read(graphics)
        Catch ex As XmlException
        End Try
        Dim udps = If(document?.SelectNodes("/" & GraphicsXml.Root & "/" & UdpElement)?.OfType(Of XmlElement)().ToArray(), Array.Empty(Of XmlElement)())
        If udps.Length <> 1 Then Return New TelemetryPlan With {.Note = "No engine or braking rumble: F1 2020's graphics settings file has no single <motion><udp> element for its telemetry. Start F1 2020 normally once so that it writes it again."}
        Dim udp = udps(0)
        If Not String.Equals(udp.GetAttribute("enabled"), "true", StringComparison.OrdinalIgnoreCase) Then Return New TelemetryPlan With {.Mode = "session", .Port = SessionPort}
        Dim port As Integer
        If Not Integer.TryParse(udp.GetAttribute("port"), Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, port) OrElse port < 1 OrElse port > 65535 Then
            Return New TelemetryPlan With {.Note = "No engine or braking rumble: your own UDP telemetry has no valid port."}
        End If
        Dim format = udp.GetAttribute("format")
        If format <> "2020" Then
            Return New TelemetryPlan With {.Note = "No engine or braking rumble: your own UDP telemetry (port " & port.ToString(Globalization.CultureInfo.InvariantCulture) & ") sends format " &
                If(format = "", "(none)", format) & "; they need format 2020. Your telemetry setting is left as it is."}
        End If
        Return New TelemetryPlan With {.Mode = "own", .Port = port}
    End Function

    ' The session's changes to hardware_settings_config.xml: the telemetry turned on when the plan stages it.
    Public Function SessionChanges(telemetry As TelemetryPlan) As IReadOnlyList(Of GraphicsChange)
        If telemetry Is Nothing OrElse Not telemetry.Staged Then Return Array.Empty(Of GraphicsChange)()
        Return SessionUdp.Select(Function(item) SessionFiles.Change(UdpElement, item.Name, item.Value)).ToArray()
    End Function

    ' F12020VR_RUMBLE and F12020VR_RUMBLE_FX for the proxy: only what differs from off.
    Public Sub Configure(start As ProcessStartInfo, settings As LauncherSettings, telemetry As TelemetryPlan)
        start.Environment.Remove(StrengthVariable) : start.Environment.Remove(TelemetryVariable)
        If settings.RumbleStrength <> 100 Then start.Environment(StrengthVariable) = settings.RumbleStrength.ToString(Globalization.CultureInfo.InvariantCulture)
        If Effects(settings) AndAlso telemetry IsNot Nothing AndAlso telemetry.Mode <> "" Then
            start.Environment(TelemetryVariable) = String.Format(Globalization.CultureInfo.InvariantCulture, "{0},{1},{2},{3}", settings.RumbleEngine, settings.RumbleBraking, telemetry.Port, telemetry.Mode)
        End If
    End Sub

    ' For session.txt: the choices and where the telemetry came from.
    Public Function Summary(settings As LauncherSettings, telemetry As TelemetryPlan) As String
        Dim source = If(Not Effects(settings), "off", If(telemetry Is Nothing OrElse telemetry.Mode = "", "none (" & If(telemetry?.Note, "") & ")", telemetry.Mode & " port " & telemetry.Port.ToString(Globalization.CultureInfo.InvariantCulture)))
        Return String.Format(Globalization.CultureInfo.InvariantCulture, "strength {0}%, engine {1}%, braking {2}%, telemetry {3}", settings.RumbleStrength, settings.RumbleEngine, settings.RumbleBraking, source)
    End Function
End Module
