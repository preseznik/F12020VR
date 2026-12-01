Imports System.Threading

' The package inventory written by tools/package.ps1 (and tools/build.ps1 for a development build).
Public Class PackageManifest
    Public Property Version As String = ""
    Public Property Channel As String = "Stable"
    Public Property Files As New Dictionary(Of String, String)
End Class

Public NotInheritable Class Package
    ' The DX12 proxy (dxgi.dll for F1_2020_dx12.exe), the VR target since 2026-12-01.
    Public Const ProxyPayload As String = "payload/dxgi.dll"
    ' Development builds only (tools/build.ps1), never packaged: the DX11 research proxy (d3d11.dll for F1_2020.exe),
    ' whose observers the camera research is pinned to.
    Public Const ResearchProxyPayload As String = "payload/research/d3d11.dll"

    ' The game-folder file name a payload is placed as.
    Public Shared Function ProxyName(payload As String) As String
        If payload = ProxyPayload Then Return SessionFiles.Dx12Proxy
        If payload = ResearchProxyPayload Then Return "d3d11.dll"
        Throw New ArgumentException("Unknown payload.")
    End Function

    Public Shared Function Manifest(context As InstallContext) As PackageManifest
        Dim path = IO.Path.Combine(context.PackageRoot, "package.json")
        SafeFiles.NoLinks(path)
        If Not File.Exists(path) Then Throw New IOException("This F12020VR folder is incomplete (package.json is missing). Install F12020VR again.")
        Dim value = SafeFiles.ReadJson(Of PackageManifest)(path)
        If value.Files Is Nothing Then Throw New IOException("package.json lists no files. Install F12020VR again.")
        Return value
    End Function

    ' The payload's path after its hash matched the inventory.
    Public Shared Function Verified(context As InstallContext, relative As String) As String
        Dim inventory = Manifest(context)
        Dim expected As String = Nothing
        If Not inventory.Files.TryGetValue(relative, expected) Then Throw New IOException(If(relative = ResearchProxyPayload, "This build has no research proxy (development builds only).", "This F12020VR folder is incomplete: " & relative & " is missing. Install F12020VR again."))
        Dim path = IO.Path.Combine(context.PackageRoot, relative.Replace("/"c, "\"c))
        SafeFiles.NoLinks(path)
        If Not File.Exists(path) OrElse SafeFiles.Hash(path) <> expected.ToLowerInvariant() Then Throw New IOException(relative & " is missing or damaged. Install F12020VR again.")
        Return path
    End Function

    ' The hashes of the proxies this package can place, so that recovery and refusal recognise them.
    Public Shared Function ProxyHashes(context As InstallContext) As HashSet(Of String)
        Dim result As New HashSet(Of String)(StringComparer.OrdinalIgnoreCase)
        Dim inventory = Manifest(context)
        For Each relative In {ProxyPayload, ResearchProxyPayload, "payload/d3d11.dll"}
            Dim hash As String = Nothing
            If inventory.Files.TryGetValue(relative, hash) Then result.Add(hash.ToLowerInvariant())
        Next
        Return result
    End Function
End Class

' The game folder's dxgi.dll or d3d11.dll is the only file the worker touches, from the package's own payload, so
' that the administrator retry (a game in Program Files) cannot be pointed elsewhere. Adapted from DiRT2VR
' launcher/Installation.vb Worker (05d3cf9): try without elevation first, retry elevated only on access denied.
Public NotInheritable Class Worker
    Public Shared Sub Run(context As InstallContext, operation As String, payload As String, expectedHash As String, Optional proxyName As String = SessionFiles.Dx12Proxy)
        context.ValidateGame() : context.RequireClosed()
        Dim files As New SessionFiles(context)
        If operation = "install-proxy" Then proxyName = Package.ProxyName(payload)
        Dim target = files.ProxyPathFor(proxyName)
        SafeFiles.NoLinks(target)
        Select Case operation
            Case "install-proxy"
                Dim source = Package.Verified(context, payload)
                Dim hash = SafeFiles.Hash(source)
                files.RequireProxySlot(Package.ProxyHashes(context), proxyName)
                If Not File.Exists(target) OrElse SafeFiles.Hash(target) <> hash Then
                    Try
                        SafeFiles.WriteAtomic(target, File.ReadAllBytes(source))
                    Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                        ex.Data("F12020VR.Target") = target : ex.Data("F12020VR.FileOperation") = "copy the VR proxy" : Throw
                    End Try
                End If
            Case "remove-proxy"
                ' Only a proxy this package can place, and only the one the journal recorded.
                If Not File.Exists(target) Then Return
                Dim current = SafeFiles.Hash(target)
                If current <> expectedHash OrElse Not Package.ProxyHashes(context).Contains(current) Then Throw New IOException("The game folder's " & proxyName & " is not F12020VR's proxy; it was left in place: " & target)
                Try
                    SafeFiles.SetReadOnly(target, False) : File.Delete(target)
                Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                    ex.Data("F12020VR.Target") = target : ex.Data("F12020VR.FileOperation") = "remove the VR proxy" : Throw
                End Try
            Case Else
                Throw New ArgumentException("Unknown file operation.")
        End Select
    End Sub

    Public Shared Sub Invoke(context As InstallContext, operation As String, Optional payload As String = "", Optional expectedHash As String = "", Optional proxyName As String = "")
        Dim start As New ProcessStartInfo(Environment.ProcessPath) With {.UseShellExecute = False, .CreateNoWindow = True}
        For Each item In {"--worker", operation, "--game", context.GameRoot, "--owner-base", IO.Path.GetDirectoryName(context.UserRoot)}
            start.ArgumentList.Add(item)
        Next
        If payload <> "" Then start.ArgumentList.Add("--payload") : start.ArgumentList.Add(payload)
        If expectedHash <> "" Then start.ArgumentList.Add("--expect") : start.ArgumentList.Add(expectedHash)
        If proxyName <> "" Then start.ArgumentList.Add("--proxy-name") : start.ArgumentList.Add(proxyName)
        Dim token = Guid.NewGuid().ToString("N")
        Dim resultPath = WorkerFailure.ResultPath(context, token)
        start.ArgumentList.Add("--worker-result") : start.ArgumentList.Add(token)
        Dim attempts As New List(Of WorkerFailure)
        Try
            For Each elevated In {False, True}
                ' Created under the playing user's account; the elevated worker only replaces this result.
                SafeFiles.SaveJson(resultPath, New WorkerFailure)
                If elevated Then
                    ' Only this fixed-purpose worker elevates; it never starts the game.
                    start.UseShellExecute = True : start.Verb = "runas" : start.WindowStyle = ProcessWindowStyle.Hidden
                    start.ArgumentList.Add("--worker-elevated")
                End If
                Dim exitCode As Integer
                Try
                    Using child = Process.Start(start)
                        child.WaitForExit() : exitCode = child.ExitCode
                    End Using
                Catch ex As ComponentModel.Win32Exception
                    Dim failure = WorkerFailure.FromException(operation, elevated, ex)
                    failure.ExitCode = ex.NativeErrorCode : attempts.Add(failure)
                    Throw New IOException(WorkerFailure.FailureMessage(context, attempts), ex)
                End Try
                If exitCode = 0 Then Return
                attempts.Add(WorkerFailure.ReadResult(resultPath, operation, elevated, exitCode))
                If elevated OrElse exitCode <> 5 Then Throw New IOException(WorkerFailure.FailureMessage(context, attempts))
            Next
        Finally
            Try
                File.Delete(resultPath)
            Catch
                ' Keep the operation's own result if removing the temporary report fails.
            End Try
        End Try
    End Sub
End Class
