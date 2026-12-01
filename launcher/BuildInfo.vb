Imports System.Reflection

' The launcher's version, release channel (tools/package.ps1 -Channel) and build, as DiRT2VR's BuildInfo shows them.
Public NotInheritable Class BuildInfo
    Public Shared ReadOnly Property Version As String
        Get
            Return If(GetType(BuildInfo).Assembly.GetName().Version?.ToString(3), "0.0.0")
        End Get
    End Property

    Public Shared ReadOnly Property FullVersion As String
        Get
            Return If(GetType(BuildInfo).Assembly.GetCustomAttribute(Of AssemblyInformationalVersionAttribute)()?.InformationalVersion, Version)
        End Get
    End Property

    Public Shared ReadOnly Property Channel As String
        Get
            Dim value = GetType(BuildInfo).Assembly.GetCustomAttributes(Of AssemblyMetadataAttribute)().FirstOrDefault(Function(a) a.Key = "ReleaseChannel")?.Value
            Return If(value = "Experimental", "Experimental", "Stable")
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
