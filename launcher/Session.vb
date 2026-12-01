Public Module Session
    ' Adapted from DIRT3VR launcher/Session.vb (0bb2fdf). Whether F1 2020 accepts this direct start (it calls
    ' SteamAPI_RestartAppIfNecessary) or needs steam -applaunch is researched in ProJict 9dd5509f.
    Public Function DesktopStartInfo(context As InstallContext) As ProcessStartInfo
        Dim start As New ProcessStartInfo(Path.Combine(context.GameRoot, InstallContext.ExecutableName)) With {.UseShellExecute = False, .WorkingDirectory = context.GameRoot}
        For Each key In start.Environment.Keys.Where(Function(k) k.StartsWith("F12020VR_", StringComparison.OrdinalIgnoreCase)).ToArray()
            start.Environment.Remove(key)
        Next
        start.Environment.Remove("XR_RUNTIME_JSON")
        start.Environment("SteamAppId") = InstallContext.SteamAppId
        start.Environment("SteamGameId") = InstallContext.SteamAppId
        Return start
    End Function

    ' A desktop launch changes no game files, so it needs no recovery journal yet.
    Public Function LaunchDesktop(context As InstallContext, settings As LauncherSettings) As Process
        If settings.SkipStartupMovies Then Throw New IOException("Startup logo skipping is not available yet.")
        context.RequireClosed() : context.ValidateGame()
        settings.Save(context)
        Dim game = Process.Start(DesktopStartInfo(context))
        Try
            If game Is Nothing Then Throw New IOException("F1 2020 could not start.")
            WriteLaunchStatus(context, "starting", "Waiting for the rendered game window.", game.Id, DateTime.UtcNow)
            Return game
        Catch
            game?.Dispose()
            Throw
        End Try
    End Function

    Public Sub WriteLaunchStatus(context As InstallContext, stage As String, message As String,
                                 processId As Integer, requestedUtc As DateTime,
                                 Optional exitCode As Integer? = Nothing, Optional windowClass As String = "", Optional mode As String = "desktop")
        Try
            SafeFiles.SaveJson(Path.Combine(context.UserRoot, "logs", "last-launch.json"),
                               New With {.schema = 1, .mode = mode, .stage = stage, .requestedUtc = requestedUtc,
                                         .updatedUtc = DateTime.UtcNow, .processId = processId, .gameRoot = context.GameRoot,
                                         .exitCode = exitCode, .windowClass = windowClass, .message = message})
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
            ' Logging must not misreport or stop an already-started game.
        End Try
    End Sub
End Module
