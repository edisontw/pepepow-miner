param(
  [string]$BuildDirectory = "v014-windows-release",
  [string]$CudaBuildDirectory = "cuda-v014-release",
  [string]$BundleVersion = "0.1.4",
  [string]$OutputDirectory = "",
  [string]$QtBin = "D:\Dev\msys64\ucrt64\bin",
  [string]$Msys2Root = "D:\Dev\msys64",
  [string]$CudaToolkitRoot = "D:\Dev\pepepow-cuda-toolkit-13.3.1-overlay",
  [string]$GuiExecutablePath = "",
  [string]$CpuMinerExecutablePath = "",
  [string]$CudaMinerExecutablePath = "",
  [string]$CudaEngineExecutablePath = "",
  [string]$CpuOracleExecutablePath = "",
  [switch]$InspectInputsOnly
)

$ErrorActionPreference = "Stop"
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\.."))
$buildRoot = [System.IO.Path]::GetFullPath((Join-Path $repoRoot "build"))
function Resolve-BuildDirectory([string]$Path) {
  if ([System.IO.Path]::IsPathRooted($Path)) {
    return [System.IO.Path]::GetFullPath($Path)
  }
  return [System.IO.Path]::GetFullPath((Join-Path $buildRoot $Path))
}
function Resolve-ArtifactPath([string]$Path, [string]$Fallback) {
  if ([string]::IsNullOrWhiteSpace($Path)) { $Path = $Fallback }
  if ([System.IO.Path]::IsPathRooted($Path)) {
    return [System.IO.Path]::GetFullPath($Path)
  }
  return [System.IO.Path]::GetFullPath((Join-Path $repoRoot $Path))
}
$buildDirectoryPath = Resolve-BuildDirectory $BuildDirectory
$cudaBuildDirectoryPath = Resolve-BuildDirectory $CudaBuildDirectory
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
  $OutputDirectory = "desktop-alpha-owner-$((Get-Date).ToString('yyyyMMdd-HHmmss'))"
}
$outputPath = [System.IO.Path]::GetFullPath((Join-Path $buildRoot $OutputDirectory))
$resolvedQtBin = [System.IO.Path]::GetFullPath($QtBin)
$expectedQtBin = [System.IO.Path]::GetFullPath((Join-Path $Msys2Root "ucrt64\bin"))
if (-not $resolvedQtBin.Equals($expectedQtBin, [System.StringComparison]::OrdinalIgnoreCase)) {
  throw "QtBin must be the UCRT64 bin directory under Msys2Root. Expected $expectedQtBin, got $resolvedQtBin"
}
if (-not (Test-Path -LiteralPath $CudaToolkitRoot -PathType Container)) {
  throw "CUDA Toolkit source directory was not found: $CudaToolkitRoot"
}
$buildPrefix = $buildRoot.TrimEnd('\') + '\'
if (-not $outputPath.StartsWith($buildPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
  throw "OutputDirectory must stay under the ignored build directory."
}
if (Test-Path -LiteralPath $outputPath) {
  throw "Refusing to overwrite an existing Owner bundle: $outputPath"
}

$guiSource = Resolve-ArtifactPath $GuiExecutablePath (Join-Path $buildDirectoryPath "gui\pepepow-desktop-alpha.exe")
$cpuMinerSource = Resolve-ArtifactPath $CpuMinerExecutablePath (Join-Path $buildDirectoryPath "pepepow-live-cpu-miner.exe")
$cudaMinerSource = Resolve-ArtifactPath $CudaMinerExecutablePath (Join-Path $buildDirectoryPath "pepepow-live-miner.exe")
$cudaEngineSource = Resolve-ArtifactPath $CudaEngineExecutablePath (Join-Path $cudaBuildDirectoryPath "Release\pepepow-cuda-hoohash-search.exe")
$cpuOracleSource = Resolve-ArtifactPath $CpuOracleExecutablePath (Join-Path $cudaBuildDirectoryPath "pepepow-hoohash-digest-core-oracle.exe")
$requiredSources = @($guiSource, $cpuMinerSource, $cudaMinerSource, $cudaEngineSource, $cpuOracleSource)
foreach ($source in $requiredSources) {
  if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
    throw "Required Alpha component is missing: $source"
  }
}

$windeployqt = Join-Path $QtBin "windeployqt.exe"
$objdump = Join-Path $QtBin "objdump.exe"
$pluginRoot = Join-Path (Split-Path $QtBin -Parent) "share\qt6\plugins"
$offscreenPluginSource = Join-Path $pluginRoot "platforms\qoffscreen.dll"
$pacman = Join-Path $Msys2Root "usr\bin\pacman.exe"
if (-not (Test-Path -LiteralPath $windeployqt -PathType Leaf)) {
  throw "windeployqt.exe was not found under QtBin: $QtBin"
}
if (-not (Test-Path -LiteralPath $objdump -PathType Leaf)) {
  throw "objdump.exe was not found under QtBin: $QtBin"
}
if (-not (Test-Path -LiteralPath $pluginRoot -PathType Container)) {
  throw "Qt plugin source directory was not found: $pluginRoot"
}
if (-not (Test-Path -LiteralPath $offscreenPluginSource -PathType Leaf)) {
  throw "Qt offscreen platform plugin was not found: $offscreenPluginSource"
}
if (-not (Test-Path -LiteralPath $pacman -PathType Leaf)) {
  throw "MSYS2 pacman.exe was not found: $pacman"
}
$runtimeNames = @("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll", "libcrypto-4-x64.dll")
foreach ($name in $runtimeNames) {
  if (-not (Test-Path -LiteralPath (Join-Path $QtBin $name) -PathType Leaf)) {
    throw "Required MinGW/OpenSSL runtime DLL is missing: $(Join-Path $QtBin $name)"
  }
}
$vcRuntimeNames = @("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
foreach ($name in $vcRuntimeNames) {
  if (-not (Test-Path -LiteralPath (Join-Path $env:WINDIR "System32\$name") -PathType Leaf)) {
    throw "The local Windows installation lacks required CUDA engine runtime: $name"
  }
}

if ($InspectInputsOnly) {
  Write-Output "Owner Desktop Alpha v$BundleVersion input preflight (no package files created)"
  foreach ($source in $requiredSources) {
    $hash = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash.ToLowerInvariant()
    Write-Output "$([System.IO.Path]::GetFileName($source)) | SHA256 $hash | $source"
  }
  $cachePath = Join-Path $cudaBuildDirectoryPath "CMakeCache.txt"
  if (Test-Path -LiteralPath $cachePath -PathType Leaf) {
    $cacheEntry = Select-String -LiteralPath $cachePath -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=' | Select-Object -First 1
    if ($null -ne $cacheEntry) {
      Write-Output "CMake source directory: $($cacheEntry.Line)"
    } else {
      Write-Output "CMake source directory: unavailable (cache entry not found)"
    }
  } else {
    Write-Output "CMake source directory: unavailable (optional cache not found at $cachePath)"
  }
  return
}

New-Item -ItemType Directory -Path $outputPath | Out-Null
$binDirectory = Join-Path $outputPath "bin"
$cudaDirectory = Join-Path $outputPath "cuda"
New-Item -ItemType Directory -Path $binDirectory, $cudaDirectory | Out-Null
Copy-Item -LiteralPath $guiSource -Destination $outputPath
Copy-Item -LiteralPath $cpuMinerSource -Destination $binDirectory
Copy-Item -LiteralPath $cudaMinerSource -Destination $binDirectory
Copy-Item -LiteralPath $cudaEngineSource -Destination $cudaDirectory
Copy-Item -LiteralPath $cpuOracleSource -Destination $cudaDirectory

$previousPath = $env:PATH
try {
  $env:PATH = "$QtBin;$env:PATH"
  & $windeployqt --release --compiler-runtime --no-translations --dir $outputPath `
    (Join-Path $outputPath "pepepow-desktop-alpha.exe")
  if ($LASTEXITCODE -ne 0) { throw "windeployqt failed with exit code $LASTEXITCODE" }
} finally {
  $env:PATH = $previousPath
}
Copy-Item -LiteralPath $offscreenPluginSource -Destination (Join-Path $outputPath "platforms\qoffscreen.dll") -Force

foreach ($name in $runtimeNames) {
  Copy-Item -LiteralPath (Join-Path $QtBin $name) -Destination $outputPath -Force
  Copy-Item -LiteralPath (Join-Path $QtBin $name) -Destination $binDirectory -Force
}
foreach ($name in $vcRuntimeNames) {
  Copy-Item -LiteralPath (Join-Path $env:WINDIR "System32\$name") -Destination $cudaDirectory -Force
}
$runtimeSourceByName = @{}
foreach ($name in $runtimeNames) { $runtimeSourceByName[$name] = Join-Path $QtBin $name }
foreach ($name in $vcRuntimeNames) {
  $runtimeSourceByName[$name] = Join-Path $env:WINDIR "System32\$name"
}

# Qt's MinGW DLLs have their own runtime imports. windeployqt places the Qt DLLs
# and plugins but does not copy every transitive MinGW dependency, so resolve
# the PE import closure into the app directory. Windows and API-set DLLs remain
# operating-system dependencies.
$moduleQueue = [System.Collections.Generic.Queue[System.IO.FileInfo]]::new()
$packagedNames = [System.Collections.Generic.HashSet[string]]::new(
  [System.StringComparer]::OrdinalIgnoreCase)
$systemDllNames = [System.Collections.Generic.HashSet[string]]::new(
  [System.StringComparer]::OrdinalIgnoreCase)
foreach ($file in Get-ChildItem -LiteralPath (Join-Path $env:WINDIR "System32") -File) {
  $systemDllNames.Add($file.Name) | Out-Null
}
foreach ($file in Get-ChildItem -LiteralPath $outputPath -File -Recurse) {
  $packagedNames.Add($file.Name) | Out-Null
  if ($file.Extension -in @(".exe", ".dll")) { $moduleQueue.Enqueue($file) }
}
$rootDependencyNames = [System.Collections.Generic.List[string]]::new()
while ($moduleQueue.Count -gt 0) {
  $module = $moduleQueue.Dequeue()
  $imports = & $objdump -p $module.FullName 2>$null
  if ($LASTEXITCODE -ne 0) { throw "Could not inspect PE imports for $($module.Name)" }
  foreach ($line in $imports) {
    if ($line -notmatch "DLL Name:\s*(.+)$") { continue }
    $dependency = $Matches[1].Trim()
    if ($packagedNames.Contains($dependency)) { continue }
    if ($dependency.StartsWith("api-ms-win-", [System.StringComparison]::OrdinalIgnoreCase)) { continue }
    if ($dependency.StartsWith("ext-ms-win-", [System.StringComparison]::OrdinalIgnoreCase)) { continue }
    if ($systemDllNames.Contains($dependency)) { continue }
    $dependencySource = Join-Path $QtBin $dependency
    if (-not (Test-Path -LiteralPath $dependencySource -PathType Leaf)) {
      $pluginCandidate = Get-ChildItem -LiteralPath $pluginRoot -File -Recurse -Filter $dependency |
        Select-Object -First 1
      if ($null -eq $pluginCandidate) {
        throw "Unresolved package dependency '$dependency' imported by $($module.Name)"
      }
      $dependencySource = $pluginCandidate.FullName
    }
    $dependencyTarget = Join-Path $outputPath $dependency
    Copy-Item -LiteralPath $dependencySource -Destination $dependencyTarget
    $dependencyFile = Get-Item -LiteralPath $dependencyTarget
    $packagedNames.Add($dependency) | Out-Null
    $rootDependencyNames.Add($dependency) | Out-Null
    $runtimeSourceByName[$dependency] = $dependencySource
    $moduleQueue.Enqueue($dependencyFile)
  }
}

# Record the exact source package, package version, declared license, and
# license texts for every bundled MSYS2 DLL. Qt plugins live under share/qt6;
# ordinary Qt/MinGW dependencies come from ucrt64/bin. Fail closed if a file
# cannot be mapped to the same UCRT64 installation used by the build.
function Get-PacmanField([string]$DescriptionPath, [string]$FieldName) {
  $lines = Get-Content -LiteralPath $DescriptionPath
  $marker = "%$FieldName%"
  $index = [Array]::IndexOf($lines, $marker)
  if ($index -lt 0) { return "unknown" }
  $values = [System.Collections.Generic.List[string]]::new()
  for ($i = $index + 1; $i -lt $lines.Count; $i++) {
    if ([string]::IsNullOrWhiteSpace($lines[$i]) -or $lines[$i] -match '^%[^%]+%$') { break }
    $values.Add($lines[$i])
  }
  if ($values.Count -eq 0) { return "unknown" }
  return ($values -join " ")
}

function Get-PacmanOwner([string]$SourcePath) {
  $unixPath = $SourcePath.Replace('\', '/')
  $ownership = & $pacman -Qo $unixPath 2>$null
  if ($LASTEXITCODE -ne 0 -or $ownership -notmatch 'is owned by (\S+) (\S+)') {
    throw "No MSYS2 package owns bundled runtime file: $SourcePath"
  }
  return [pscustomobject]@{ Name = $Matches[1]; Version = $Matches[2] }
}

$dllRecords = [System.Collections.Generic.List[object]]::new()
$packageNames = [System.Collections.Generic.HashSet[string]]::new(
  [System.StringComparer]::OrdinalIgnoreCase)
foreach ($dll in Get-ChildItem -LiteralPath $outputPath -File -Recurse -Filter "*.dll") {
  $relative = $dll.FullName.Substring($outputPath.Length).TrimStart('\')
  if ($relative -match '^cuda\\(msvcp140|vcruntime140(?:_1)?)\.dll$') {
    $version = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($dll.FullName).FileVersion
    $dllRecords.Add([pscustomobject]@{
      Path = $relative; Origin = "Microsoft Windows System32; local Owner host copy"
      Package = "Microsoft Visual C++ Runtime"; Version = $version
      License = "Microsoft runtime terms; local Owner testing only; public redistribution review pending"
      LicenseFiles = "Not separately copied; do not redistribute this private bundle"
    })
    continue
  }

  $topLevelDirectory = $relative.Split('\')[0]
  if (Test-Path -LiteralPath (Join-Path $pluginRoot $topLevelDirectory) -PathType Container) {
    $source = Join-Path $pluginRoot $relative
  } elseif ($runtimeSourceByName.ContainsKey($dll.Name)) {
    $source = $runtimeSourceByName[$dll.Name]
  } else {
    $source = Join-Path $QtBin $dll.Name
  }
  if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
    throw "Could not map packaged DLL to its UCRT64 source: $relative"
  }
  $owner = Get-PacmanOwner $source
  $packageNames.Add($owner.Name) | Out-Null
  $description = Get-ChildItem -LiteralPath (Join-Path $Msys2Root "var\lib\pacman\local") `
    -Directory -Filter "$($owner.Name)-*" | Select-Object -First 1
  if ($null -eq $description) { throw "Missing local pacman metadata for $($owner.Name)" }
  $descPath = Join-Path $description.FullName "desc"
  $version = Get-PacmanField $descPath "VERSION"
  $license = Get-PacmanField $descPath "LICENSE"
  $projectUrl = Get-PacmanField $descPath "URL"
  if ($version -ne $owner.Version) { throw "Pacman version mismatch for $($owner.Name)" }

  $dllRecords.Add([pscustomobject]@{
    Path = $relative; Origin = "MSYS2 UCRT64 package $($owner.Name)"
    Package = $owner.Name; Version = $version; License = $license; Url = $projectUrl
    LicenseFiles = "THIRD-PARTY-LICENSES/$($owner.Name)/ (copied package license texts)"
  })
}

$licenseRoot = Join-Path $outputPath "THIRD-PARTY-LICENSES"
New-Item -ItemType Directory -Path $licenseRoot | Out-Null
foreach ($package in $packageNames) {
  $packageFiles = & $pacman -Ql $package
  if ($LASTEXITCODE -ne 0) { throw "Could not list installed files for $package" }
  foreach ($line in $packageFiles) {
    if ($line -notmatch '^\S+\s+(/ucrt64/share/licenses/.+)$') { continue }
    $unixLicense = $Matches[1]
    $relativeLicense = $unixLicense.Substring("/ucrt64/share/licenses/".Length).TrimStart('/')
    $licenseLeaf = Split-Path -Leaf $relativeLicense
    $licenseExtension = [System.IO.Path]::GetExtension($licenseLeaf).ToLowerInvariant()
    if ($licenseExtension -notin @(".txt", ".md", ".ijg", ".runtime", ".lib") -and
        $licenseLeaf -notmatch '^(LICENSE|LICENCE|COPYING|COPYRIGHT|NOTICE|README)([._-].*)?$') {
      continue
    }
    $sourceLicense = Join-Path (Join-Path $Msys2Root "ucrt64") ($unixLicense.TrimStart('/').Substring("ucrt64/".Length).Replace('/', '\'))
    if (-not (Test-Path -LiteralPath $sourceLicense -PathType Leaf)) { continue }
    $destinationLicense = Join-Path (Join-Path $licenseRoot $package) $relativeLicense
    New-Item -ItemType Directory -Path (Split-Path $destinationLicense -Parent) -Force | Out-Null
    Copy-Item -LiteralPath $sourceLicense -Destination $destinationLicense -Force
  }
}

$inventoryLines = [System.Collections.Generic.List[string]]::new()
$inventoryLines.Add("PEPEPOW Miner private Windows Owner Alpha — bundled DLL provenance")
$inventoryLines.Add("Generated by New-OwnerDesktopAlphaBundle.ps1. This is not distribution clearance.")
$inventoryLines.Add("Distribution License Compliance remains a separate pre-release gate.")
$inventoryLines.Add("")
foreach ($record in $dllRecords | Sort-Object Path) {
  $hash = (Get-FileHash -LiteralPath (Join-Path $outputPath $record.Path) -Algorithm SHA256).Hash.ToLowerInvariant()
  $inventoryLines.Add("$($record.Path) | SHA256 $hash")
  $inventoryLines.Add("  Origin: $($record.Origin)")
  $inventoryLines.Add("  Package/version: $($record.Package) $($record.Version)")
  if ($record.Url) { $inventoryLines.Add("  Upstream project: $($record.Url)") }
  $inventoryLines.Add("  Declared license: $($record.License)")
  $inventoryLines.Add("  License text: $($record.LicenseFiles)")
}
$inventoryLines.Add("")
$inventoryLines.Add("CUDA engine was built with the CUDA Toolkit recorded in the CMake cache.")
$cachePath = Join-Path $cudaBuildDirectoryPath "CMakeCache.txt"
$toolkitVersionFile = Join-Path $CudaToolkitRoot "version.json"
if (-not (Test-Path -LiteralPath $toolkitVersionFile -PathType Leaf)) {
  throw "CUDA Toolkit version.json is missing from the selected toolkit source."
}
$toolkitRelease = (Get-Content -LiteralPath $toolkitVersionFile -Raw | ConvertFrom-Json).cuda.version
$nvccVersion = "not recorded"
if (Test-Path -LiteralPath $cachePath) {
  $cache = Get-Content -LiteralPath $cachePath -Raw
  if ($cache -match 'FIND_PACKAGE_MESSAGE_DETAILS_CUDAToolkit:INTERNAL=.*\[(v[0-9.]+\([^)]+\))\]\s*(?:\r?\n|$)') {
    $nvccVersion = $Matches[1]
  }
}
$inventoryLines.Add("  Source: local NVIDIA CUDA Toolkit $toolkitRelease ($nvccVersion); no Toolkit DLL is bundled, and public package redistribution review remains pending.")
$inventoryLines.Add("  Windows Universal C Runtime is supplied by Windows 10/11 and is not bundled separately.")
$cudaImports = & $objdump -p $cudaEngineSource
$cudaRuntimeImports = @($cudaImports | Where-Object { $_ -match 'DLL Name:\s*cudart64_' })
if ($cudaRuntimeImports.Count -eq 0) {
  $inventoryLines.Add("  CUDA runtime DLL imports: none in PE import table; nvcuda.dll is dynamically loaded from the compatible NVIDIA driver at runtime.")
} else {
  $inventoryLines.Add("  CUDA runtime DLL imports: $($cudaRuntimeImports -join ', ')")
}
$cudaEngineAscii = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($cudaEngineSource))
$driverRuntimeNames = @("nvcuda.dll", "nvcudart_hybrid64.dll") |
  Where-Object { $cudaEngineAscii.IndexOf($_, [System.StringComparison]::OrdinalIgnoreCase) -ge 0 }
if ($driverRuntimeNames -notcontains "nvcuda.dll") {
  throw "CUDA engine does not contain its expected NVIDIA driver API dependency marker."
}
$inventoryLines.Add("  NVIDIA driver runtime components resolved at GPU startup: $($driverRuntimeNames -join ', '); supplied by a compatible installed display driver, not bundled.")
Set-Content -LiteralPath (Join-Path $outputPath "THIRD-PARTY-DLLS.txt") -Value $inventoryLines -Encoding UTF8

$sourceSha = (& git -C $repoRoot rev-parse HEAD).Trim()
$bundleGuide = @"
PEPEPOW Miner — Private Windows Desktop Alpha v$BundleVersion (Owner testing only)

This local bundle is not an official release. Do not publish or redistribute it.
Distribution License Compliance remains an independent pre-release gate.

Start: double-click Start-OwnerDesktopAlpha.cmd, or run pepepow-desktop-alpha.exe.
The application opens with Miner CLI selected and never starts mining automatically.
Mock simulation is in Developer options and never contacts a pool or mines.
Choose Continuous mining for a normal session. It runs until Stop, Exit, or an
unrecoverable error. Bounded test is for acceptance runs and supports up to seven
days. Choose POOL or SOLO; the PEPEPOW LAB preset selects its matching endpoint, or choose
Custom endpoint for another Stratum pool. Enter a public payout address, select CPU
or NVIDIA CUDA, then press Start mining explicitly.

When CUDA is selected, One-shot remains the default engine. Persistent is an
experimental opt-in mode; the GUI displays the selected engine and matrix-cache
hit/miss diagnostics. The app does not silently switch engines if one fails. A
candidate must pass both helper-side and parent-side complete pinned-Core CPU
digest verification before it can be submitted.

The payout address is not saved by default. Enable “Remember public payout address
on this device” only if you want it in local user settings. It is excluded from the
event log and diagnostics. CUDA candidates continue to receive CPU full-digest recheck.
When CUDA is selected, the dashboard can show read-only NVIDIA utilization,
temperature, power, core clock, and memory clock from nvidia-smi. If those readings
are unavailable, mining may still work with a compatible driver. Expand Diagnostics
and use Export cleaned diagnostics to save the allowlisted GUI-filtered event stream;
it is not raw Miner output.

Use Stop to request cooperative shutdown. Wait for the CLI process to exit before
closing Windows or moving the folder. Keep the whole folder together; bin/ contains
the CPU/CUDA CLI programs, and cuda/ contains the engine, CPU oracle, and VC runtime.
The bundle includes MinGW/OpenSSL and Qt runtime DLLs for this private Alpha.
CUDA requires a compatible NVIDIA display driver (which provides nvcuda.dll); no
CUDA Toolkit installation or Toolkit PATH entry is required to run the bundle.

Source commit at packaging: $sourceSha
"@
Set-Content -LiteralPath (Join-Path $outputPath "OWNER-TESTING.txt") -Value $bundleGuide -Encoding UTF8
$bundleReadme = @"
PEPEPOW Miner Desktop Alpha v$BundleVersion - private Owner testing package

This is a local acceptance package, not an official release. Do not publish or
redistribute it. Distribution License Compliance remains a separate gate.

Setup: extract the complete folder to any writable location and keep its contents
together. Start with Start-OwnerDesktopAlpha.cmd. The GUI opens without starting
mining. Choose POOL or SOLO, CPU or NVIDIA CUDA, configure a public payout address,
then press Start mining explicitly. Mock simulation is a local UI test mode and
never contacts a pool. CUDA candidates must pass both helper-side and parent-side
pinned-Core full-digest verification before they can be submitted.

CUDA uses One-shot by default. Persistent is experimental and must be selected
manually; the GUI shows the selected engine and matrix-cache diagnostics and does
not silently fall back to another engine.

Contents include the Desktop Alpha GUI, CPU and CUDA CLI programs, CUDA search
engine, CPU digest oracle, required application DLLs, third-party DLL provenance,
and per-file SHA-256 checksums. CUDA needs a compatible installed NVIDIA driver.
The local test guide is OWNER-TESTING.txt.

Build source commit: $sourceSha
"@
Set-Content -LiteralPath (Join-Path $outputPath "README.txt") -Value $bundleReadme -Encoding UTF8

$requiredRelativePaths = @(
  "README.txt", "pepepow-desktop-alpha.exe", "Qt6Core.dll", "Qt6Gui.dll", "Qt6Widgets.dll",
  "platforms\qwindows.dll", "libgcc_s_seh-1.dll", "libstdc++-6.dll",
  "bin\pepepow-live-cpu-miner.exe", "bin\pepepow-live-miner.exe",
  "bin\libcrypto-4-x64.dll", "cuda\pepepow-cuda-hoohash-search.exe",
  "cuda\pepepow-hoohash-digest-core-oracle.exe", "cuda\msvcp140.dll",
  "cuda\vcruntime140.dll", "cuda\vcruntime140_1.dll"
)
$requiredRelativePaths += $rootDependencyNames
$fileCheckLines = ($requiredRelativePaths | Sort-Object -Unique |
  ForEach-Object { '  "%ALPHA_ROOT%' + $_ + '"' }) -join "`n"
$launcherTemplate = @'
@echo off
setlocal
set "ALPHA_ROOT=%~dp0"
set "PATH=%ALPHA_ROOT%;%ALPHA_ROOT%bin;%ALPHA_ROOT%cuda;%PATH%"
set "MISSING=0"
for %%F in (
__REQUIRED_ALPHA_FILES__
) do if not exist "%%~F" (
  echo Missing required Alpha file: %%~F
  set "MISSING=1"
)
if "%MISSING%"=="1" (
  echo Restore the complete Owner Alpha folder before starting it.
  pause
  exit /b 2
)
"%ALPHA_ROOT%pepepow-desktop-alpha.exe" %*
set "ALPHA_EXIT=%ERRORLEVEL%"
if not "%ALPHA_EXIT%"=="0" (
  echo Desktop Alpha exited with code %ALPHA_EXIT%.
  pause
)
exit /b %ALPHA_EXIT%
'@
$launcher = $launcherTemplate.Replace("__REQUIRED_ALPHA_FILES__", $fileCheckLines)
Set-Content -LiteralPath (Join-Path $outputPath "Start-OwnerDesktopAlpha.cmd") -Value $launcher -Encoding ASCII

$manifestPath = Join-Path $outputPath "SHA256SUMS.txt"
$manifestLines = Get-ChildItem -LiteralPath $outputPath -File -Recurse |
  Where-Object { $_.FullName -ne $manifestPath } |
  Sort-Object FullName |
  ForEach-Object {
    $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    $relative = $_.FullName.Substring($outputPath.Length).TrimStart('\')
    "$hash  $relative"
  }
Set-Content -LiteralPath $manifestPath -Value $manifestLines -Encoding ASCII

Write-Output "Owner Desktop Alpha bundle created: $outputPath"
Write-Output "Source commit: $sourceSha"
Write-Output "Files: $((Get-ChildItem -LiteralPath $outputPath -File -Recurse).Count)"
& (Join-Path $PSScriptRoot "Test-OwnerDesktopAlphaBundle.ps1") `
  -BundleDirectory $outputPath -Objdump $objdump -RelocationSmoke
