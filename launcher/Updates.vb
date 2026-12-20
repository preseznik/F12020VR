Imports System.Net.Http
Imports System.Text.Json
Imports System.Text.RegularExpressions
Imports System.Threading

' Update checks against GitHub Releases, as in DiRT2VR, GRID2VR and DIRT3VR (ported from DIRT3VR
' launcher/Updates.vb 0bb2fdf, itself from DiRT2VR). Releases are tagged vX.Y.Z (experimental: a prerelease, or a
' version such as 0.2.0-beta.1) and carry F12020VR-<version>-Setup.exe; GitHub's own SHA-256 digest of that asset is
' verified before setup starts. The releases must be readable without a GitHub account (a public repository).

' SemVer precedence, including alpha.10 > alpha.2; build metadata is not an update.
Public NotInheritable Class ReleaseVersion
    Implements IComparable(Of ReleaseVersion)
    Private ReadOnly core As Long()
    Private ReadOnly pre As String()
    Public ReadOnly Text As String

    Private Sub New(value As String, numbers As Long(), identifiers As String())
        Text = value : core = numbers : pre = identifiers
    End Sub

    Public Shared Function Parse(value As String) As ReleaseVersion
        If value Is Nothing OrElse value.Length > 150 Then Throw New IOException("Invalid release version.")
        Dim match = Regex.Match(value, "^v?(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(?:-([0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$")
        If Not match.Success Then Throw New IOException("Invalid release version.")
        Dim numbers(2) As Long
        For i = 0 To 2
            If Not Long.TryParse(match.Groups(i + 1).Value, numbers(i)) Then Throw New IOException("Invalid release version.")
        Next
        Dim ids = If(match.Groups(4).Success, match.Groups(4).Value.Split("."c), Array.Empty(Of String)())
        If ids.Any(Function(id) id.Length > 1 AndAlso id(0) = "0"c AndAlso id.All(Function(c) c >= "0"c AndAlso c <= "9"c)) Then Throw New IOException("Invalid prerelease version.")
        Return New ReleaseVersion(value.TrimStart("v"c).Split("+"c)(0), numbers, ids)
    End Function

    Public Function CompareTo(other As ReleaseVersion) As Integer Implements IComparable(Of ReleaseVersion).CompareTo
        For i = 0 To 2
            Dim order = core(i).CompareTo(other.core(i))
            If order <> 0 Then Return order
        Next
        If pre.Length = 0 OrElse other.pre.Length = 0 Then Return If(pre.Length = other.pre.Length, 0, If(pre.Length = 0, 1, -1))
        For i = 0 To Math.Min(pre.Length, other.pre.Length) - 1
            Dim a = pre(i), b = other.pre(i)
            Dim an = a.All(Function(c) c >= "0"c AndAlso c <= "9"c), bn = b.All(Function(c) c >= "0"c AndAlso c <= "9"c)
            Dim order As Integer
            If an AndAlso bn Then
                order = a.Length.CompareTo(b.Length)
                If order = 0 Then order = String.CompareOrdinal(a, b)
            ElseIf an <> bn Then
                order = If(an, -1, 1)
            Else
                order = String.CompareOrdinal(a, b)
            End If
            If order <> 0 Then Return order
        Next
        Return pre.Length.CompareTo(other.pre.Length)
    End Function
End Class

Public NotInheritable Class ReleaseUpdate
    Public Property IsExperimental As Boolean
    Public Property Version As ReleaseVersion
    Public Property Page As String
    Public Property Download As String
    Public Property Digest As String
    Public Property Size As Long
    Public Property AssetName As String

    Public Function Describe() As String
        Return If(IsExperimental, "Experimental", "Stable") & " version " & Version.Text
    End Function
End Class

Public NotInheritable Class UpdateService
    Public Const Repository As String = "https://github.com/preseznik/F12020VR"
    Public Const Releases As String = Repository & "/releases"
    Public Const Api As String = "https://api.github.com/repos/preseznik/F12020VR/releases?per_page=100"
    Private Const ApiPath As String = "/repos/preseznik/F12020VR/releases"
    Public Const NoPublicReleases As String = "No public F12020VR releases yet. Check the Releases page on GitHub later."
    Private Const MaxDownload As Long = 512L * 1024 * 1024
    Private ReadOnly client As HttpClient

    Public Sub New(value As HttpClient)
        client = value
    End Sub

    Public Shared Function CreateClient() As HttpClient
        Dim http As New HttpClient With {.Timeout = TimeSpan.FromMinutes(10)}
        http.DefaultRequestHeaders.UserAgent.ParseAdd("F12020VR/" & BuildInfo.Version)
        http.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json")
        http.DefaultRequestHeaders.Add("X-GitHub-Api-Version", "2022-11-28")
        Return http
    End Function

    Public Shared Function SelectUpdate(json As String, current As String, includeExperimental As Boolean) As ReleaseUpdate
        Return SelectRelease(json, current, includeExperimental)
    End Function

    Public Shared Function SelectStable(json As String) As ReleaseUpdate
        Return SelectRelease(json, Nothing, False)
    End Function

    Private Shared Function SelectRelease(json As String, current As String, includeExperimental As Boolean) As ReleaseUpdate
        Dim installed = If(current Is Nothing, Nothing, ReleaseVersion.Parse(current))
        Dim newest As ReleaseUpdate = Nothing
        Using document = JsonDocument.Parse(json)
            For Each release In document.RootElement.EnumerateArray()
                Try
                    If release.GetProperty("draft").GetBoolean() Then Continue For
                    Dim tag = release.GetProperty("tag_name").GetString()
                    Dim version = ReleaseVersion.Parse(tag)
                    Dim experimental = release.GetProperty("prerelease").GetBoolean() OrElse version.Text.Contains("-"c)
                    If Not includeExperimental AndAlso experimental Then Continue For
                    If (installed IsNot Nothing AndAlso version.CompareTo(installed) <= 0) OrElse (newest IsNot Nothing AndAlso version.CompareTo(newest.Version) <= 0) Then Continue For
                    Dim assetName = "F12020VR-" & version.Text & "-Setup.exe"
                    Dim candidate As New ReleaseUpdate With {.Version = version, .IsExperimental = experimental, .Page = Releases & "/tag/" & Uri.EscapeDataString(tag)}
                    For Each releaseAsset In release.GetProperty("assets").EnumerateArray()
                        If releaseAsset.GetProperty("name").GetString() <> assetName OrElse releaseAsset.GetProperty("state").GetString() <> "uploaded" Then Continue For
                        Dim url = releaseAsset.GetProperty("browser_download_url").GetString()
                        Dim expected = Repository & "/releases/download/" & Uri.EscapeDataString(tag) & "/" & assetName
                        Dim digest As JsonElement
                        Dim hash = If(releaseAsset.TryGetProperty("digest", digest) AndAlso digest.ValueKind = JsonValueKind.String, digest.GetString(), "")
                        Dim size = releaseAsset.GetProperty("size").GetInt64()
                        ' Only the exact installer URL of this repository, with GitHub's SHA-256, is ever downloaded.
                        If url <> expected OrElse Not Regex.IsMatch(hash, "^sha256:[0-9a-fA-F]{64}$") OrElse size <= 0 OrElse size > MaxDownload Then Continue For
                        candidate.Download = url : candidate.Digest = hash.Substring(7)
                        candidate.Size = size : candidate.AssetName = assetName
                    Next
                    newest = candidate
                Catch ex As Exception When TypeOf ex Is KeyNotFoundException OrElse TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is IOException OrElse TypeOf ex Is FormatException
                    ' Ignore malformed or unrelated release entries; never follow their URLs.
                End Try
            Next
        End Using
        Return newest
    End Function

    Public Function CheckAsync(current As String, includeExperimental As Boolean, token As CancellationToken) As Task(Of ReleaseUpdate)
        Return ReadReleasesAsync(Function(json) SelectUpdate(json, current, includeExperimental), token)
    End Function

    Public Function CheckStableAsync(token As CancellationToken) As Task(Of ReleaseUpdate)
        Return ReadReleasesAsync(AddressOf SelectStable, token)
    End Function

    Private Async Function ReadReleasesAsync(selectRelease As Func(Of String, ReleaseUpdate), token As CancellationToken) As Task(Of ReleaseUpdate)
        Dim newest As ReleaseUpdate = Nothing, page As String = Api
        Dim visited As New HashSet(Of String)(StringComparer.Ordinal)
        Using timeout = CancellationTokenSource.CreateLinkedTokenSource(token)
            timeout.CancelAfter(TimeSpan.FromSeconds(20))
            While page IsNot Nothing
                If Not visited.Add(page) OrElse visited.Count > 100 Then Throw New IOException("Invalid release pagination.")
                Using response = Await client.GetAsync(page, timeout.Token)
                    ' A private or missing repository answers 404 to anonymous requests.
                    If response.StatusCode = Net.HttpStatusCode.NotFound Then Throw New IOException(NoPublicReleases)
                    If CInt(response.StatusCode) = 403 OrElse CInt(response.StatusCode) = 429 Then Throw New IOException("GitHub's update-check limit was reached. Try again later or open the Releases page.")
                    response.EnsureSuccessStatusCode()
                    Dim candidate = selectRelease(Await response.Content.ReadAsStringAsync(timeout.Token))
                    If candidate IsNot Nothing AndAlso (newest Is Nothing OrElse candidate.Version.CompareTo(newest.Version) > 0) Then newest = candidate
                    page = Nothing
                    Dim links As IEnumerable(Of String) = Nothing
                    If response.Headers.TryGetValues("Link", links) Then
                        For Each link In links
                            For Each match As Match In Regex.Matches(link, "<([^>]+)>;\s*rel=""next""")
                                Dim nextPage = match.Groups(1).Value
                                Dim address As Uri = Nothing
                                If Not Uri.TryCreate(nextPage, UriKind.Absolute, address) OrElse address.Scheme <> "https" OrElse address.Host <> "api.github.com" OrElse Not address.IsDefaultPort OrElse address.UserInfo <> "" OrElse address.Fragment <> "" OrElse
                                   address.AbsolutePath <> ApiPath OrElse Not Regex.IsMatch(address.Query, "^\?(per_page=100&page=[1-9][0-9]*|page=[1-9][0-9]*&per_page=100)$") Then Throw New IOException("Invalid release pagination URL.")
                                page = nextPage
                            Next
                        Next
                    End If
                End Using
            End While
        End Using
        Return newest
    End Function

    Public Function DownloadAsync(update As ReleaseUpdate, folder As String, progress As IProgress(Of Integer), token As CancellationToken) As Task(Of String)
        ' Disk flush, hashing and antivirus inspection must not block the window thread.
        Return Task.Run(Function() DownloadCoreAsync(update, folder, progress, token), token)
    End Function

    Private Async Function DownloadCoreAsync(update As ReleaseUpdate, folder As String, progress As IProgress(Of Integer), token As CancellationToken) As Task(Of String)
        If update.Download Is Nothing Then Throw New IOException("This release has no verifiable installer. Open the release notes to install it manually.")
        SafeFiles.NoLinks(folder) : Directory.CreateDirectory(folder)
        ' Earlier downloads are only kept until the next update; they never run again.
        For Each previous In Directory.EnumerateFiles(folder, "*-F12020VR-*-Setup.exe*").ToArray()
            If Regex.IsMatch(Path.GetFileName(previous), "\A[0-9a-f]{32}-F12020VR-[0-9A-Za-z.\-]+-Setup\.exe(\.part|\.sha256)?\z") Then
                Try
                    File.Delete(previous)
                Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                End Try
            End If
        Next
        Dim target = Path.Combine(folder, Guid.NewGuid().ToString("N") & "-" & update.AssetName)
        Dim temporary = target & ".part"
        Try
            Using timeout = CancellationTokenSource.CreateLinkedTokenSource(token)
                timeout.CancelAfter(TimeSpan.FromMinutes(10))
                token = timeout.Token
                Using response = Await client.GetAsync(update.Download, HttpCompletionOption.ResponseHeadersRead, token)
                    response.EnsureSuccessStatusCode()
                    Using source = Await response.Content.ReadAsStreamAsync(token), output As New FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 81920, True)
                        Dim buffer(81919) As Byte, total As Long, lastPercent As Integer = -1
                        While True
                            Dim count = Await source.ReadAsync(buffer, token)
                            If count = 0 Then Exit While
                            total += count
                            If total > update.Size OrElse total > MaxDownload Then Throw New IOException("The update download was larger than GitHub reported. It was discarded.")
                            Await output.WriteAsync(buffer.AsMemory(0, count), token)
                            Dim percent = CInt(total * 100 \ update.Size)
                            If percent <> lastPercent Then progress?.Report(percent)
                            lastPercent = percent
                        End While
                        output.Flush(True)
                        If total <> update.Size Then Throw New IOException("The update download was incomplete. Please try again.")
                    End Using
                End Using
                token.ThrowIfCancellationRequested()
                If Not String.Equals(SafeFiles.Hash(temporary), update.Digest, StringComparison.OrdinalIgnoreCase) Then Throw New IOException("The update's checksum does not match GitHub. The download was discarded.")
                token.ThrowIfCancellationRequested()
                File.Move(temporary, target)
                ' Its receipt (Cleanup.vb): a later cleanup removes the installer only while it is as it was downloaded.
                Try
                    Cleanup.WriteReceipt(target, update.Digest, update.Size)
                Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                End Try
                Return target
            End Using
        Finally
            If File.Exists(temporary) Then File.Delete(temporary)
        End Try
    End Function

    ' Setup refuses while F1 2020 runs or file recovery is pending; restore first so it can continue.
    Public Shared Function PrepareInstallerAsync(context As InstallContext, token As CancellationToken) As Task
        Return Task.Run(Sub()
                            token.ThrowIfCancellationRequested()
                            context.RequireClosed()
                            If New SessionFiles(context).Pending Then VrSession.Exclusive(Sub() VrSession.Restore(context))
                            token.ThrowIfCancellationRequested()
                            If New SessionFiles(context).Pending Then Throw New IOException("Original game files could not be restored. Use Restore original files, then update.")
                        End Sub, token)
    End Function

    ' Setup installs into <game>\F12020VR, so pass the current game folder.
    Public Shared Function InstallerStartInfo(installer As String, game As String) As ProcessStartInfo
        Dim start As New ProcessStartInfo(installer) With {.UseShellExecute = True}
        start.ArgumentList.Add("/DIR=" & game) : start.ArgumentList.Add("/NORESTART")
        Return start
    End Function

    ' Installed packages carry package.json from tools/package.ps1; development builds (tools/build.ps1 stages a
    ' package.json with the channel "Development") and test builds don't check automatically.
    Public Shared Function IsInstalledPackage(context As InstallContext) As Boolean
        Dim inventory = Path.Combine(context.PackageRoot, "package.json")
        Try
            If Not File.Exists(inventory) Then Return False
            Using document = JsonDocument.Parse(File.ReadAllBytes(inventory))
                Dim channel As JsonElement
                Return document.RootElement.TryGetProperty("channel", channel) AndAlso channel.ValueKind = JsonValueKind.String AndAlso
                       (channel.GetString() = "Stable" OrElse channel.GetString() = "Experimental")
            End Using
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is JsonException OrElse TypeOf ex Is UnauthorizedAccessException
            Return False
        End Try
    End Function
End Class

Public NotInheritable Class UpdatePreferences
    Public Property Version As Integer = 1
    Public Property IncludeExperimentalReleases As Boolean = False

    Private Shared Function PathFor(context As InstallContext) As String
        Return Path.Combine(context.UserRoot, "update-preferences.json")
    End Function

    ' Without a saved choice an Experimental build keeps receiving Experimental releases (F12020VR starts in the
    ' Experimental ring); a Stable build only Stable ones. Unreadable preferences never opt into experimental releases.
    Public Shared Function Load(context As InstallContext, Optional experimentalBuild As Boolean? = Nothing) As UpdatePreferences
        Try
            Dim stored = PathFor(context)
            If Not File.Exists(stored) Then Return New UpdatePreferences With {.IncludeExperimentalReleases = experimentalBuild.GetValueOrDefault(BuildInfo.Experimental)}
            Dim value = SafeFiles.ReadJson(Of UpdatePreferences)(stored)
            If value IsNot Nothing AndAlso value.Version = 1 Then Return value
        Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is JsonException OrElse TypeOf ex Is UnauthorizedAccessException
        End Try
        Return New UpdatePreferences()
    End Function

    Public Shared Sub Save(context As InstallContext, includeExperimental As Boolean)
        Dim stored = PathFor(context)
        SafeFiles.NoLinks(stored)
        SafeFiles.SaveJson(stored, New UpdatePreferences With {.IncludeExperimentalReleases = includeExperimental})
    End Sub

    ' Before returning to an older stable release, keep a copy of the preferences it may not understand, and turn
    ' experimental updates off so the stable release isn't replaced again at once.
    Public Shared Function PrepareRollback(context As InstallContext) As String
        Dim backup = Path.Combine(context.UserRoot, "updates", "rollback-preferences", DateTime.UtcNow.ToString("yyyyMMdd-HHmmss", Globalization.CultureInfo.InvariantCulture) & "-" & Guid.NewGuid().ToString("N"))
        SafeFiles.NoLinks(backup)
        Directory.CreateDirectory(backup)
        For Each name In {"settings.json", "window-preferences.json", "update-preferences.json", "vr-layer-bypasses.json"}
            Dim source = Path.Combine(context.UserRoot, name)
            SafeFiles.NoLinks(source)
            If File.Exists(source) Then File.Copy(source, Path.Combine(backup, name))
        Next
        Save(context, False)
        Return backup
    End Function
End Class
