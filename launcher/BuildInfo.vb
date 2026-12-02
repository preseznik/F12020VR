Imports System.Reflection

' The launcher's version, release channel (tools/package.ps1 -Channel) and build, as DiRT2VR's BuildInfo shows them.
Public NotInheritable Class BuildInfo
    Private Sub New()
    End Sub

    ' The informational version without build metadata, so a prerelease (0.2.0-beta.1) keeps its suffix.
    Public Shared ReadOnly Property FullVersion As String
        Get
            Return If(GetType(BuildInfo).Assembly.GetCustomAttribute(Of AssemblyInformationalVersionAttribute)()?.InformationalVersion,
                      If(GetType(BuildInfo).Assembly.GetName().Version?.ToString(3), "0.0.0"))
        End Get
    End Property

    Public Shared ReadOnly Property Version As String
        Get
            Return FullVersion.Split("+"c)(0)
        End Get
    End Property

    ' Set by tools/package.ps1 -Channel (F12020VR.vbproj ReleaseChannel); development builds are Stable.
    Public Shared ReadOnly Property ReleaseChannel As String
        Get
            Return GetType(BuildInfo).Assembly.GetCustomAttributes(Of AssemblyMetadataAttribute)().FirstOrDefault(Function(a) a.Key = "ReleaseChannel")?.Value
        End Get
    End Property

    Public Shared ReadOnly Property Experimental As Boolean
        Get
            Return IsExperimental(ReleaseChannel, Version)
        End Get
    End Property

    ' An Experimental-ring build keeps a plain version (0.1.0, as DiRT2VR, GRID2VR and DIRT3VR); a prerelease version
    ' (0.2.0-beta.1) is experimental whatever the channel says.
    Public Shared Function IsExperimental(channel As String, buildVersion As String) As Boolean
        Return String.Equals(channel, "Experimental", StringComparison.Ordinal) OrElse If(buildVersion, "").Contains("-"c)
    End Function

    Public Shared ReadOnly Property Channel As String
        Get
            Return If(Experimental, "Experimental", "Stable")
        End Get
    End Property

    Public Shared ReadOnly Property BuildDate As String
        Get
            Try
                Return File.GetLastWriteTimeUtc(Environment.ProcessPath).ToString("yyyy-MM-dd", Globalization.CultureInfo.InvariantCulture)
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is ArgumentException
                Return ""
            End Try
        End Get
    End Property
End Class
