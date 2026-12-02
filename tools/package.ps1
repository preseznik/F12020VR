[CmdletBinding()]
param([switch]$SkipBuild, [string]$InnoCompiler = "$env:LOCALAPPDATA\Programs\Inno Setup 7\ISCC.exe", [ValidateSet('Stable', 'Experimental')][string]$Channel = 'Experimental')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (!$SkipBuild) { & "$PSScriptRoot/build.ps1" }
[xml]$project = Get-Content -LiteralPath "$root/launcher/F12020VR.vbproj" -Raw
$version = [string]$project.Project.PropertyGroup.Version
$output = Join-Path "$root/artifacts/packages" ($version + '-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
if (Test-Path -LiteralPath $output) { throw 'Package directory already exists.' }
$stage = Join-Path $output 'F12020VR'
New-Item -ItemType Directory -Path "$stage/payload", "$stage/licenses/OpenXR" -Force | Out-Null
& dotnet publish "$root/launcher/F12020VR.vbproj" -c Release -o "$output/publish" --nologo "-p:ReleaseChannel=$Channel"
if ($LASTEXITCODE) { throw 'Launcher publish failed.' }
Copy-Item -LiteralPath "$output/publish/F12020VR.exe" -Destination $stage
Copy-Item -LiteralPath "$root/build/native/bin/dx12/dxgi.dll", "$root/build/native/bin/F12020VR.RuntimeProbe.exe", "$root/build/driving-input/driving_input.dll" -Destination "$stage/payload"
Copy-Item -LiteralPath "$root/README.md" -Destination $stage
Copy-Item -LiteralPath "$root/.deps/minhook/LICENSE.txt" -Destination "$stage/licenses/MinHook.txt"
Copy-Item -LiteralPath "$root/.deps/OpenXR-SDK/LICENSE" -Destination "$stage/licenses/OpenXR/LICENSE.txt"
Get-ChildItem -LiteralPath "$root/.deps/OpenXR-SDK/LICENSES" -File | Copy-Item -Destination "$stage/licenses/OpenXR"
$capabilities = @{
    schema = 1
    supportedExeSha256 = 'c3b62b2f256645a3db7e4b1e5c7f384df2f6c86619aa2d1705ba9d4ea9760e97'
    stereoVerified = $false
    experimentalInteractive = $false
    runtimes = @('vdxr', 'steamvr', 'other', 'system')
    milestone = 'DX12: head-tracked 3D in races (one eye per game frame at the headset resolution), menus on a flat screen'
}
$jsonEncoding = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText("$stage/runtime-capabilities.json", ($capabilities | ConvertTo-Json -Depth 3), $jsonEncoding)
$files = @{}
Get-ChildItem -LiteralPath $stage -Recurse -File | ForEach-Object {
    # Files came directly from this staging directory. Substring also works in
    # Windows PowerShell 5.1, whose .NET Framework lacks GetRelativePath.
    $relative = $_.FullName.Substring($stage.Length + 1).Replace('\','/')
    $files[$relative] = (Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()
}
$inventory = @{ schema=1; version=$version; channel=$Channel; builtUtc=[DateTime]::UtcNow.ToString('o'); stereoVerified=$false; files=$files }
[IO.File]::WriteAllText("$stage/package.json", ($inventory | ConvertTo-Json -Depth 4), $jsonEncoding)
$zip = Join-Path $output "F12020VR-$version.zip"
Compress-Archive -LiteralPath $stage -DestinationPath $zip
if (!(Test-Path -LiteralPath $InnoCompiler)) { throw "Inno compiler not found: $InnoCompiler. ZIP is at $zip" }
# The installer packages the same staged folder into <game>\F12020VR.
& $InnoCompiler "/DStage=$stage" "/DPackageVersion=$version" (Join-Path $root 'installer\F12020VR.iss')
if ($LASTEXITCODE) { throw 'Installer compilation failed.' }
$setup = Join-Path $output "F12020VR-$version-Setup.exe"
Get-Item -LiteralPath $zip, $setup | ForEach-Object {
    (Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant() + '  ' + $_.Name
} | Set-Content -LiteralPath (Join-Path $output 'SHA256SUMS.txt') -Encoding ascii
Write-Output "Portable package: $stage"
Write-Output "Archive: $zip"
Write-Output "Installer: $setup"
