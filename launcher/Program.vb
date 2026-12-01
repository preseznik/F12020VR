Imports System.Windows.Forms

' Adapted from DIRT3VR launcher/Program.vb (0bb2fdf). The recovery workers and the windowless --launch
' session return with the F1 2020 session design (ProJict 4fc4a27b); nothing here changes game files yet.
Public Module Program
    <STAThread>
    Public Function Main(arguments As String()) As Integer
        Try
            If arguments.Contains("--discover") Then
                ' Setup asks for the detected game folder before choosing its destination.
                SafeFiles.WriteAtomic(Argument(arguments, "--discover", Nothing), Text.Encoding.UTF8.GetBytes(Path.TrimEndingDirectorySeparator(Discovery.GamePath())))
                Return 0
            End If
            Dim context As New InstallContext(Argument(arguments, "--game", Discovery.GamePath()))
            If arguments.Contains("--check-install") OrElse arguments.Contains("--check-uninstall") Then
                ' Setup and uninstall must not replace or remove the launcher mid-session.
                If arguments.Contains("--check-install") Then context.ValidateGame()
                If InstallContext.GameRunning() Then Throw New IOException("Close F1 2020 first.")
                If arguments.Contains("--check-install") Then Console.WriteLine("Supported F1 2020 executable (Steam build 6711724). VR is not available in this build yet.")
                Return 0
            End If
            If arguments.Contains("--probe-runtime") Then
                Dim settings = LauncherSettings.Load(context)
                settings.RuntimeMode = Argument(arguments, "--runtime", settings.RuntimeMode)
                settings.Validate()
                If settings.RuntimeMode = "steamvr" Then
                    settings.SteamRuntimeManifest = Argument(arguments, "--manifest", settings.SteamRuntimeManifest)
                ElseIf settings.RuntimeMode = "other" Then
                    settings.OtherRuntimeManifest = Argument(arguments, "--manifest", settings.OtherRuntimeManifest)
                Else
                    settings.VdxrRuntimeManifest = Argument(arguments, "--manifest", settings.VdxrRuntimeManifest)
                End If
                Console.WriteLine(VrRuntime.ProbeAsync(context, settings).GetAwaiter().GetResult())
                Return 0
            End If
            Application.SetCompatibleTextRenderingDefault(False)
            Application.SetHighDpiMode(HighDpiMode.PerMonitorV2)
            Application.SetColorMode(SystemColorMode.System)
            Application.EnableVisualStyles()
            ' One launcher per Windows sign-in: starting it again shows the running window.
            Using instance As New SingleInstance("F12020VR")
                If Not instance.Primary Then
                    instance.SignalPrimary()
                    Return 0
                End If
                Return RunLauncher(context, instance)
            End Using
        Catch ex As Exception
            Dim errorLog = Array.IndexOf(arguments, "--error-log")
            If errorLog >= 0 AndAlso errorLog + 1 < arguments.Length Then
                Try
                    SafeFiles.WriteAtomic(arguments(errorLog + 1), Text.Encoding.UTF8.GetBytes(ex.Message))
                Catch
                    ' The nonzero exit code still reports the failure to Setup.
                End Try
            End If
            If arguments.Any(Function(a) a.StartsWith("--check", StringComparison.Ordinal) OrElse a = "--probe-runtime" OrElse a = "--discover") Then
                Console.Error.WriteLine(ex.Message)
            Else
                MessageBox.Show(ex.Message, "F12020VR", MessageBoxButtons.OK, MessageBoxIcon.Error)
            End If
            Return 1
        End Try
    End Function

    Private Function RunLauncher(context As InstallContext, instance As SingleInstance) As Integer
        ' Setup and uninstall detect a running launcher through this name.
        Dim running As System.Threading.Mutex = Nothing
        Try
            running = New System.Threading.Mutex(False, "Global\F12020VR.Session")
        Catch ex As Exception When TypeOf ex Is UnauthorizedAccessException OrElse TypeOf ex Is System.Threading.WaitHandleCannotBeOpenedException
            ' Installer detection is optional; the launcher does not depend on it.
        End Try
        Try
            Using mainWindow As New MainForm(context)
                instance.Listen(Sub()
                                    Try
                                        If mainWindow.IsHandleCreated AndAlso Not mainWindow.IsDisposed Then mainWindow.BeginInvoke(New Action(AddressOf mainWindow.ShowFromBackground))
                                    Catch ex As Exception When TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is ObjectDisposedException
                                        ' The launcher is closing.
                                    End Try
                                End Sub)
                Application.Run(mainWindow)
            End Using
        Finally
            running?.Dispose()
        End Try
        Return 0
    End Function

    Public Function Argument(args As String(), key As String, fallback As String) As String
        Dim index = Array.IndexOf(args, key)
        If index < 0 Then Return fallback
        If index + 1 >= args.Length OrElse args(index + 1).StartsWith("--", StringComparison.Ordinal) Then Throw New ArgumentException("Missing value for " & key)
        Return args(index + 1)
    End Function
End Module
