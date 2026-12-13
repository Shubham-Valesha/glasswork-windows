<#
.SYNOPSIS
Builds Glasswork's Windows installer: one file that, opened, installs the app for whoever
opened it, or updates an installation already there. See windows/packaging/glasswork.iss.

.DESCRIPTION
    windows/packaging/build_installer.ps1             build the release app, then the installer
    windows/packaging/build_installer.ps1 -NoBuild    package the release build already there

Writes build\windows\installer\Glasswork-Setup-<version>-x64.exe. Double-click it, or hand it
to someone. The version comes from pubspec.yaml, so bump it there for every release: that is
what the installer compares to tell an update from a reinstall.

The Visual C++ runtime the app links against is packed with it, so the machine it lands on
needs nothing installed first. Compiling it needs Inno Setup 6 — see the README.

-Sign puts a signature on the app and on the installer, which is what takes the "unknown
publisher" notice away for whoever downloads it. Which certificate to sign with is
-CertificateThumbprint (one already in the store, which is what an EV certificate on a token
gives) or -CertificatePath with -CertificatePassword (a .pfx, which is what CI has); with
neither, signtool picks one itself. Signing needs signtool.exe, from the Windows SDK, and a
certificate bought for the purpose: nothing here can conjure either.

For tests: -Source DIR packages DIR instead of the release build, -Version V labels it,
-Output FILE says where the installer goes, and -Iscc PATH names the Inno Setup compiler.
#>
[CmdletBinding()]
param(
  [switch] $NoBuild,
  [string] $Source = "",
  [string] $Version = "",
  [string] $Output = "",
  [string] $Iscc = "",
  [switch] $Sign,
  [string] $CertificateThumbprint = "",
  [string] $CertificatePath = "",
  [string] $CertificatePassword = "",
  [string] $TimestampUrl = "http://timestamp.digicert.com"
)

$ErrorActionPreference = "Stop"

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = (Resolve-Path (Join-Path $here "..\..")).Path

# A folder to pack instead of the release build is what the tests pass, and then there is
# nothing to build.
if ($Source -ne "") { $NoBuild = $true }

if ($Version -eq "") {
  $declared = Select-String -Path (Join-Path $root "pubspec.yaml") -Pattern '^version:\s*(\S+)' |
    Select-Object -First 1
  if (-not $declared) { throw "pubspec.yaml does not say what version this is" }
  $Version = $declared.Matches[0].Groups[1].Value
}
# "0.6.2+14": the whole thing is the version, the part before "+" is what the file is called,
# and Windows' own version fields have room for numbers only.
$fileVersion = ($Version -split '\+')[0]
$infoVersion = ((($fileVersion -split '\.') + @("0", "0"))[0..2] -join ".") + ".0"

$bundle = if ($Source -ne "") {
  (Resolve-Path $Source).Path
} else {
  Join-Path $root "build\windows\x64\runner\Release"
}

if (-not $NoBuild) {
  # The Flutter that builds the app: whichever is on the PATH, or FLUTTER=...\bin\flutter.
  $flutter = if ($env:FLUTTER) { $env:FLUTTER } else { "flutter" }
  Write-Host "Building the release app"
  & $flutter build windows --release
  if ($LASTEXITCODE -ne 0) { throw "The release build failed" }
}

if (-not (Test-Path (Join-Path $bundle "glasswork.exe"))) {
  throw "$bundle does not hold a Glasswork build"
}

$installerDir = Join-Path $root "build\windows\installer"
$stage = Join-Path $installerDir "stage"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null
Copy-Item -Path (Join-Path $bundle "*") -Destination $stage -Recurse -Force

# The Visual C++ runtime: the app and the notifications plugin both link against it, and the
# three files are the ones Microsoft lets an app carry and hand on. Without them the app
# would need the redistributable installed first.
$runtime = @("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
$crt = @(
  if ($env:VCToolsRedistDir) { Join-Path $env:VCToolsRedistDir "x64\Microsoft.VC143.CRT" }
  Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT" `
    -Directory -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName
) | Where-Object { Test-Path (Join-Path $_ "msvcp140.dll") } | Select-Object -Last 1

if ($crt) {
  foreach ($file in $runtime) { Copy-Item (Join-Path $crt $file) $stage -Force }
  Write-Host "Packing the Visual C++ runtime from $crt"
} else {
  Write-Warning "No Visual C++ runtime to pack: the app will need the redistributable installed"
}

# Signing, when asked for it. Both files matter: the installer is what someone downloads, and
# the app is what Windows names a publisher for once it is installed and running.
if ($Sign) {
  $signtool = @(
    if ($env:WindowsSdkVerBinPath) { Join-Path $env:WindowsSdkVerBinPath "x64\signtool.exe" }
    Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
      Sort-Object FullName -Descending | Select-Object -ExpandProperty FullName
  ) | Where-Object { Test-Path $_ } | Select-Object -First 1
  if (-not $signtool) { throw "Signing needs signtool.exe, which comes with the Windows SDK" }

  function Sign-WithWindows {
    param([string] $Path)
    $arguments = @("sign", "/fd", "SHA256", "/td", "SHA256", "/tr", $TimestampUrl)
    if ($CertificateThumbprint) {
      $arguments += @("/sha1", $CertificateThumbprint)
    } elseif ($CertificatePath) {
      $arguments += @("/f", $CertificatePath)
      if ($CertificatePassword) { $arguments += @("/p", $CertificatePassword) }
    } else {
      # Whatever code-signing certificate the machine has, which is what a token holds.
      $arguments += @("/a")
    }
    & $signtool @arguments $Path
    if ($LASTEXITCODE -ne 0) { throw "signtool could not sign $Path" }
    $signature = Get-AuthenticodeSignature $Path
    Write-Host "Signed $([System.IO.Path]::GetFileName($Path)): $($signature.Status)"
  }

  # The copy that goes into the installer, not the build it was taken from.
  Sign-WithWindows (Join-Path $stage "glasswork.exe")
}

if ($Iscc -eq "") {
  $Iscc = @(
    (Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe"),
    "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
    "C:\Program Files\Inno Setup 6\ISCC.exe"
  ) | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $Iscc) {
  throw "Compiling the installer needs Inno Setup 6 (https://jrsoftware.org/isdl.php)"
}

$outputPath = if ($Output -ne "") {
  $Output
} else {
  Join-Path $installerDir "Glasswork-Setup-$fileVersion-x64.exe"
}
$outputPath = [System.IO.Path]::GetFullPath($outputPath)
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $outputPath) | Out-Null

Write-Host "Building the installer"
& $Iscc "/Qp" `
  "/DAppVersion=$Version" `
  "/DAppVersionInfo=$infoVersion" `
  "/DAppFileName=$([System.IO.Path]::GetFileNameWithoutExtension($outputPath))" `
  "/DSourceDir=$stage" `
  "/DOutputDir=$(Split-Path -Parent $outputPath)" `
  (Join-Path $here "glasswork.iss")
if ($LASTEXITCODE -ne 0) { throw "Inno Setup could not build the installer" }

# The installer itself, now that it exists: the file someone downloads and opens.
if ($Sign) { Sign-WithWindows $outputPath }

Write-Host "Wrote $outputPath"
