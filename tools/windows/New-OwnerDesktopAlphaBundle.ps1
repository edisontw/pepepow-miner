param(
  [string]$BuildDirectory = "v014-windows-release",
  [string]$GuiBuildDirectory = "",
  [string]$NativeBuildDirectory = "",
  [string]$CudaBuildDirectory = "cuda-v014-release",
  [string]$BundleVersion = "0.1.4",
  [string]$OutputDirectory = "",
  [string]$QtBin = "D:\Dev\msys64\ucrt64\bin",
  [string]$Msys2Root = "D:\Dev\msys64",
  [string]$CudaToolkitRoot = "D:\Dev\pepepow-cuda-toolkit-13.3.1-overlay",
  [string]$SourceWorktreeDirectory = "",
  [string]$CoreSourceDirectory = "",
  [string]$OpenLibmSourceDirectory = "",
  [string]$Blake3SourceDirectory = "",
  [string]$OpenLibmLinkMapDirectory = "",
  [string]$QtSbomPath = "",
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
function Get-CMakeCacheValue([string]$CachePath, [string]$Name) {
  if (-not (Test-Path -LiteralPath $CachePath -PathType Leaf)) {
    throw "Required CMake cache was not found: $CachePath"
  }
  $entry = Select-String -LiteralPath $CachePath -Pattern ("^" + [regex]::Escape($Name) + ":[^=]*=") |
    Select-Object -First 1
  if ($null -eq $entry) { return "" }
  $separator = $entry.Line.IndexOf('=')
  if ($separator -lt 0) { return "" }
  return $entry.Line.Substring($separator + 1)
}
$buildDirectoryPath = Resolve-BuildDirectory $BuildDirectory
$guiBuildDirectoryPath = if ([string]::IsNullOrWhiteSpace($GuiBuildDirectory)) {
  $buildDirectoryPath
} else { Resolve-BuildDirectory $GuiBuildDirectory }
$nativeBuildDirectoryPath = if ([string]::IsNullOrWhiteSpace($NativeBuildDirectory)) {
  $buildDirectoryPath
} else { Resolve-BuildDirectory $NativeBuildDirectory }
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
if ([string]::IsNullOrWhiteSpace($SourceWorktreeDirectory)) { $SourceWorktreeDirectory = $repoRoot }
$sourceRoot = [System.IO.Path]::GetFullPath($SourceWorktreeDirectory)
if (-not (Test-Path -LiteralPath (Join-Path $sourceRoot ".git"))) {
  throw "SourceWorktreeDirectory must be a Git worktree: $sourceRoot"
}
$sourceSha = (& git -C $sourceRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $sourceSha -notmatch '^[0-9a-f]{40}$') {
  throw "Could not resolve source worktree commit: $sourceRoot"
}
$sourceStatus = @(& git -C $sourceRoot status --porcelain --untracked-files=all)
if ($LASTEXITCODE -ne 0 -or $sourceStatus.Count -gt 0) {
  throw "Source worktree must be clean before generating the bundle: $sourceRoot"
}
if ([string]::IsNullOrWhiteSpace($OpenLibmSourceDirectory) -or
    [string]::IsNullOrWhiteSpace($Blake3SourceDirectory) -or
    [string]::IsNullOrWhiteSpace($OpenLibmLinkMapDirectory)) {
  throw "OpenLibmSourceDirectory, Blake3SourceDirectory, and OpenLibmLinkMapDirectory are required for source/license provenance."
}
$openLibmRoot = [System.IO.Path]::GetFullPath($OpenLibmSourceDirectory)
$blake3Root = [System.IO.Path]::GetFullPath($Blake3SourceDirectory)
$openLibmMapRoot = [System.IO.Path]::GetFullPath($OpenLibmLinkMapDirectory)
if ([string]::IsNullOrWhiteSpace($QtSbomPath)) {
  $QtSbomPath = Join-Path $Msys2Root "ucrt64\share\qt6\sbom\qtbase-6.12.0.spdx"
}
$qtSbom = [System.IO.Path]::GetFullPath($QtSbomPath)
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

$guiSource = Resolve-ArtifactPath $GuiExecutablePath (Join-Path $guiBuildDirectoryPath "gui\pepepow-desktop-alpha.exe")
$cpuMinerSource = Resolve-ArtifactPath $CpuMinerExecutablePath (Join-Path $nativeBuildDirectoryPath "pepepow-live-cpu-miner.exe")
$cudaMinerSource = Resolve-ArtifactPath $CudaMinerExecutablePath (Join-Path $nativeBuildDirectoryPath "pepepow-live-miner.exe")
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
    throw "The build host lacks required Microsoft Visual C++ v14 runtime prerequisite: $name"
  }
}
if (-not (Test-Path -LiteralPath $qtSbom -PathType Leaf)) {
  throw "The exact Qt 6.12.0 upstream SPDX SBOM is required: $qtSbom"
}
foreach ($mapName in @("pepepow-live-cpu-miner.map", "pepepow-live-miner.map", "pepepow-hoohash-digest-core-oracle.map")) {
  if (-not (Test-Path -LiteralPath (Join-Path $openLibmMapRoot $mapName) -PathType Leaf)) {
    throw "OpenLibm link map is missing: $(Join-Path $openLibmMapRoot $mapName)"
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
$runtimeSourceByName = @{}
foreach ($name in $runtimeNames) { $runtimeSourceByName[$name] = Join-Path $QtBin $name }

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
        $licenseLeaf -notmatch '^(LICENSE|LICENCE|COPYING|COPYRIGHT|NOTICE|README)([._-].*|[0-9].*)?$') {
      continue
    }
    $sourceLicense = Join-Path (Join-Path $Msys2Root "ucrt64") ($unixLicense.TrimStart('/').Substring("ucrt64/".Length).Replace('/', '\'))
    if (-not (Test-Path -LiteralPath $sourceLicense -PathType Leaf)) {
      throw "Package $package lists a license file that is missing locally: $sourceLicense"
    }
    $destinationLicense = Join-Path (Join-Path $licenseRoot $package) $relativeLicense
    New-Item -ItemType Directory -Path (Split-Path $destinationLicense -Parent) -Force | Out-Null
    Copy-Item -LiteralPath $sourceLicense -Destination $destinationLicense -Force
  }
}

$coreSource = $CoreSourceDirectory
if ([string]::IsNullOrWhiteSpace($coreSource)) {
  $coreSource = (Get-CMakeCacheValue (Join-Path $nativeBuildDirectoryPath "CMakeCache.txt") "PEPEPOW_CORE_SOURCE_DIR")
}
$coreSource = [System.IO.Path]::GetFullPath($coreSource)
$coreExpectedSha = Get-CMakeCacheValue (Join-Path $nativeBuildDirectoryPath "CMakeCache.txt") "PEPEPOW_CORE_EXPECTED_SHA"
$coreActualSha = (& git -C $coreSource rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $coreExpectedSha -ne $coreActualSha) {
  throw "Pinned PePe-core source does not match the native build cache. Expected $coreExpectedSha, found $coreActualSha."
}
$coreStatus = @(& git -C $coreSource status --porcelain --untracked-files=all)
if ($coreStatus.Count -gt 0) {
  throw "Pinned PePe-core checkout must be clean before packaging."
}
$blake3Sha = (& git -C $blake3Root rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $blake3Sha -ne "54930c95227daaac4dcf1eb3028e2f4e0768d139") {
  throw "BLAKE3 license source must be pinned to upstream 1.5.1 (54930c95227daaac4dcf1eb3028e2f4e0768d139); found $blake3Sha."
}
$openLibmSha = (& git -C $openLibmRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $openLibmSha -ne "9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d") {
  throw "OpenLibm source does not match pinned commit 9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d."
}

$pinnedLicenseRoot = Join-Path $licenseRoot "pinned-core-sources"
$openLibmLicenseRoot = Join-Path $licenseRoot "OpenLibm"
$blake3LicenseRoot = Join-Path $licenseRoot "BLAKE3-1.5.1"
New-Item -ItemType Directory -Path $pinnedLicenseRoot, $openLibmLicenseRoot, $blake3LicenseRoot -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $coreSource "COPYING") -Destination (Join-Path $pinnedLicenseRoot "PePe-core-COPYING.txt")
Copy-Item -LiteralPath (Join-Path $openLibmRoot "LICENSE.md") -Destination (Join-Path $openLibmLicenseRoot "LICENSE.md")
$blake3LicenseSource = Join-Path $blake3Root "LICENSE"
if (-not (Test-Path -LiteralPath $blake3LicenseSource -PathType Leaf)) {
  throw "Pinned BLAKE3 license text is missing: $blake3LicenseSource"
}
Copy-Item -LiteralPath $blake3LicenseSource -Destination (Join-Path $blake3LicenseRoot "LICENSE")
Copy-Item -LiteralPath $qtSbom -Destination (Join-Path (Join-Path $licenseRoot "mingw-w64-ucrt-x86_64-qt6-base") "qtbase-6.12.0.spdx") -Force

$hoohashNotice = @"
The executable inputs include the pinned PePe-core HooHash V110 implementation.
PePe-core commit: $coreActualSha
Upstream HooHash reference cited in the pinned source headers: HoosatNetwork/hoohash commit 9634f11410a2d71be21086e813263fa007fb6810.
The pinned source files carry MIT headers and refer to the accompanying PePe-core COPYING text. Preserve the original source and historical license-transition record in THIRD_PARTY_NOTICES.md; this file is provenance, not a license conclusion.
"@
Set-Content -LiteralPath (Join-Path $pinnedLicenseRoot "HooHash-source-notice.txt") -Value $hoohashNotice -Encoding UTF8

$openLibmPatch = (& git -C $openLibmRoot diff --binary HEAD --) -join "`n"
if (-not [string]::IsNullOrWhiteSpace($openLibmPatch)) {
  Set-Content -LiteralPath (Join-Path $openLibmLicenseRoot "build-source.patch") -Value $openLibmPatch -Encoding UTF8
}

$requiredRuntimeLines = @(
  "PEPEPOW Miner Desktop Alpha v$BundleVersion — runtime prerequisites",
  "Windows 10 or Windows 11 x64 with the Universal C Runtime.",
  "Microsoft Visual C++ v14 x64 Redistributable version 14.44 or later. The package does not bundle Microsoft CRT DLLs; install the Microsoft prerequisite on the target system if absent.",
  "For CUDA mode, a compatible NVIDIA display driver that provides nvcuda.dll and the hybrid CUDA runtime components. No CUDA Toolkit installation is required.",
  "The private candidate has been smoke-tested on the Owner's Windows 11 x64 host with Microsoft CRT files 14.52.37029.0 and an RTX 3060 driver. This host observation is not a supported-platform claim.",
  "Microsoft prerequisite source: https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-170",
  "Redistribution terms for Microsoft runtime components are not assessed here because no such DLL or installer is included in this candidate."
)
Set-Content -LiteralPath (Join-Path $outputPath "RUNTIME-REQUIREMENTS.txt") -Value $requiredRuntimeLines -Encoding UTF8
$licenseReviewLines = @(
  "PEPEPOW Miner v$BundleVersion — local package-specific license review status",
  "Inventory only. This is not legal advice, a license conclusion, or distribution clearance.",
  "No third-party license grant is inferred from Owner authorization. Keep this candidate local until package-specific review is complete.",
  "",
  "Evidence included in this candidate:",
  "- Every bundled MSYS2 DLL is mapped to its installed package/version, package-manager license declaration, hash, and copied package license files in THIRD-PARTY-DLLS.txt and THIRD-PARTY-LICENSES/.",
  "- The complete Qt 6.12.0-2 package-owned SPDX inventory and the package license files are included. The SPDX lists license alternatives; this bundle does not choose or conclude a licensing route for the staged Qt modules and plugins.",
  "- The MSYS2 libgcc/libstdc++ license files include COPYING3 and COPYING.RUNTIME. Review the declared GPL-with-GCC-exception and GFDL package metadata against the exact DLL-only contents.",
  "- bzip2 and libpng are declared 'custom' by their MSYS2 package metadata; their package LICENSE files are included, but the custom declarations still need package-specific review.",
  "- Pinned PePe-core COPYING, HooHash source notice, the full OpenLibm LICENSE.md, and the pinned BLAKE3 1.5.1 upstream LICENSE are included with commit and link-member provenance.",
  "- OpenLibm was built with OPENLIBM_USE_ASM=OFF and a local build-only CMake patch. The exact selected archive members and patch hash are recorded in BUILD-PROVENANCE.txt; verify applicable per-file notices before any delivery.",
  "- Microsoft Visual C++ runtime DLLs and installers are not bundled. Their installed v14 x64 runtime is an external prerequisite described in RUNTIME-REQUIREMENTS.txt.",
  "",
  "Open items before Owner private package delivery:",
  "1. Confirm the Qt license option and source/notice/replacement obligations for the exact bundled Qt 6.12.0-2 modules, plugins, third-party code, and MSYS2 patches.",
  "2. Resolve the package-specific 'custom' license declarations for bzip2 and libpng against their included license texts.",
  "3. Review the exact selected OpenLibm source-member notices, GCC runtime exception notices, and pinned Core/HooHash/BLAKE3 provenance together with THIRD_PARTY_NOTICES.md.",
  "4. Record Owner compliance review of this exact bundle hash before transferring the package.",
  "",
  "Formal G0-G5 gates, Distribution License Compliance, ADR-0001 Proposed, and the historical 24-hour soak status are not changed by this inventory."
)
Set-Content -LiteralPath (Join-Path $outputPath "LICENSE-REVIEW.txt") -Value $licenseReviewLines -Encoding UTF8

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
$inventoryLines.Add("  Microsoft Visual C++ v14 runtime DLLs are not bundled; the x64 redistributable is a target-system prerequisite. See RUNTIME-REQUIREMENTS.txt.")
Set-Content -LiteralPath (Join-Path $outputPath "THIRD-PARTY-DLLS.txt") -Value $inventoryLines -Encoding UTF8

$bundleToolSha = (& git -C $repoRoot rev-parse HEAD).Trim()
$buildCachePaths = @{
  "Desktop GUI" = Join-Path $guiBuildDirectoryPath "CMakeCache.txt"
  "Native CPU/CUDA miners" = Join-Path $nativeBuildDirectoryPath "CMakeCache.txt"
  "CUDA helper and digest oracle" = Join-Path $cudaBuildDirectoryPath "CMakeCache.txt"
}
foreach ($cache in $buildCachePaths.GetEnumerator()) {
  if (-not (Test-Path -LiteralPath $cache.Value -PathType Leaf)) {
    throw "Build provenance CMake cache is missing for $($cache.Key): $($cache.Value)"
  }
}
$provenanceLines = [System.Collections.Generic.List[string]]::new()
$provenanceLines.Add("PEPEPOW Miner v$BundleVersion — local Windows Owner candidate build provenance")
$provenanceLines.Add("This record identifies the staged inputs; it does not certify a release or license clearance.")
$provenanceLines.Add("Source worktree commit: $sourceSha")
$provenanceLines.Add("Bundle builder source commit: $bundleToolSha")
$provenanceLines.Add("Source worktree status: clean")
$provenanceLines.Add("Native Release test hooks: disabled in the GUI build; see the validation record for separate test-only builds.")
$provenanceLines.Add("")
foreach ($cache in $buildCachePaths.GetEnumerator()) {
  $cacheHash = (Get-FileHash -LiteralPath $cache.Value -Algorithm SHA256).Hash.ToLowerInvariant()
  $cacheSourceDirectory = [System.IO.Path]::GetFullPath((Get-CMakeCacheValue $cache.Value "CMAKE_HOME_DIRECTORY"))
  $sourcePrefix = $sourceRoot.TrimEnd('\') + '\'
  if ($cacheSourceDirectory.Equals($sourceRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
    $homeLabel = "."
  } elseif ($cacheSourceDirectory.StartsWith($sourcePrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
    $homeLabel = $cacheSourceDirectory.Substring($sourcePrefix.Length)
  } else {
    throw "Build cache $($cache.Key) is outside the selected source worktree."
  }
  $cacheSourceCommit = (& git -C $cacheSourceDirectory rev-parse HEAD).Trim()
  $cacheSourceStatus = @(& git -C $cacheSourceDirectory status --porcelain --untracked-files=all)
  if ($LASTEXITCODE -ne 0 -or $cacheSourceCommit -ne $sourceSha -or $cacheSourceStatus.Count -gt 0) {
    throw "Build cache $($cache.Key) source tree must be clean at $sourceSha; found $cacheSourceCommit."
  }
  $provenanceLines.Add("Build configuration: $($cache.Key)")
  $provenanceLines.Add("  CMake source subdirectory: $homeLabel")
  $provenanceLines.Add("  Source revision/status: $cacheSourceCommit / clean")
  $provenanceLines.Add("  CMakeCache SHA-256: $cacheHash")
  foreach ($key in @("CMAKE_BUILD_TYPE", "CMAKE_GENERATOR", "CMAKE_C_COMPILER_VERSION", "CMAKE_CXX_COMPILER_VERSION", "CMAKE_CUDA_COMPILER_VERSION", "CMAKE_CUDA_ARCHITECTURES", "CMAKE_VS_PLATFORM_NAME", "PEPEPOW_CUDA_TOOLKIT_RELEASE", "PEPEPOW_CUDA_TEST_ARCHITECTURE")) {
    $value = Get-CMakeCacheValue $cache.Value $key
    if (-not [string]::IsNullOrWhiteSpace($value)) { $provenanceLines.Add("  $key = $value") }
  }
  foreach ($key in @("CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER", "CMAKE_CUDA_COMPILER")) {
    $value = Get-CMakeCacheValue $cache.Value $key
    if (-not [string]::IsNullOrWhiteSpace($value)) { $provenanceLines.Add("  $key executable = $(Split-Path -Leaf $value)") }
  }
  $provenanceLines.Add("")
}
$provenanceLines.Add("External source dependencies")
$provenanceLines.Add("  PePe-core commit: $coreActualSha; source checkout clean; native build cache pins the same revision.")
$provenanceLines.Add("  Core COPYING is included at THIRD-PARTY-LICENSES/pinned-core-sources/PePe-core-COPYING.txt.")
$coreBuildSources = @("src/crypto/hoohash/hoohash.c", "src/crypto/hoohash/hoohash.h", "src/crypto/blake3.c", "src/crypto/blake3_dispatch.c", "src/crypto/blake3_portable.c", "src/crypto/blake3.h", "src/crypto/blake3_impl.h")
foreach ($relativeSource in $coreBuildSources) {
  $sourceFile = Join-Path $coreSource ($relativeSource.Replace('/', '\'))
  if (-not (Test-Path -LiteralPath $sourceFile -PathType Leaf)) { throw "Pinned Core build source is missing: $relativeSource" }
  $sourceHash = (Get-FileHash -LiteralPath $sourceFile -Algorithm SHA256).Hash.ToLowerInvariant()
  $provenanceLines.Add("  Core source SHA-256: $relativeSource $sourceHash")
}
$provenanceLines.Add("  HooHash V110 upstream reference: HoosatNetwork/hoohash commit 9634f11410a2d71be21086e813263fa007fb6810; pinned source file headers are preserved in the source repository.")
$provenanceLines.Add("  BLAKE3 upstream 1.5.1 commit: $blake3Sha; the upstream LICENSE file containing the CC0 and Apache 2.0 alternatives is included under THIRD-PARTY-LICENSES/BLAKE3-1.5.1/.")
$blake3Comparisons = @(
  [pscustomobject]@{ Core = "src/crypto/blake3.c"; Upstream = "c/blake3.c" },
  [pscustomobject]@{ Core = "src/crypto/blake3_dispatch.c"; Upstream = "c/blake3_dispatch.c" },
  [pscustomobject]@{ Core = "src/crypto/blake3_portable.c"; Upstream = "c/blake3_portable.c" },
  [pscustomobject]@{ Core = "src/crypto/blake3.h"; Upstream = "c/blake3.h" },
  [pscustomobject]@{ Core = "src/crypto/blake3_impl.h"; Upstream = "c/blake3_impl.h" }
)
foreach ($comparison in $blake3Comparisons) {
  $coreHash = (Get-FileHash -LiteralPath (Join-Path $coreSource ($comparison.Core.Replace('/', '\'))) -Algorithm SHA256).Hash.ToLowerInvariant()
  $upstreamHash = (Get-FileHash -LiteralPath (Join-Path $blake3Root ($comparison.Upstream.Replace('/', '\'))) -Algorithm SHA256).Hash.ToLowerInvariant()
  $comparisonState = if ($coreHash -eq $upstreamHash) { "identical" } else { "modified in pinned Core" }
  $provenanceLines.Add("  BLAKE3 comparison: $($comparison.Core) SHA-256 $coreHash; upstream $($comparison.Upstream) SHA-256 $upstreamHash; $comparisonState.")
}
$provenanceLines.Add("  OpenLibm source commit: $openLibmSha; source tree has a local build-only patch recorded as THIRD-PARTY-LICENSES/OpenLibm/build-source.patch when present.")
$openLibmPatchFile = Join-Path $openLibmLicenseRoot "build-source.patch"
if (Test-Path -LiteralPath $openLibmPatchFile -PathType Leaf) {
  $openLibmPatchHash = (Get-FileHash -LiteralPath $openLibmPatchFile -Algorithm SHA256).Hash.ToLowerInvariant()
  $provenanceLines.Add("  OpenLibm build-source.patch SHA-256: $openLibmPatchHash")
}
$openLibmLibrary = Get-CMakeCacheValue (Join-Path $nativeBuildDirectoryPath "CMakeCache.txt") "OPENLIBM_LIBRARY"
if (-not (Test-Path -LiteralPath $openLibmLibrary -PathType Leaf)) { throw "Pinned OpenLibm archive from native build cache is missing: $openLibmLibrary" }
$openLibmLibraryHash = (Get-FileHash -LiteralPath $openLibmLibrary -Algorithm SHA256).Hash.ToLowerInvariant()
$provenanceLines.Add("  OpenLibm linked archive SHA-256: $openLibmLibraryHash")
$openLibmCache = Join-Path (Split-Path $openLibmLibrary -Parent) "CMakeCache.txt"
if (Test-Path -LiteralPath $openLibmCache -PathType Leaf) {
  $asmMode = Get-CMakeCacheValue $openLibmCache "OPENLIBM_USE_ASM"
  if (-not [string]::IsNullOrWhiteSpace($asmMode)) { $provenanceLines.Add("  OpenLibm OPENLIBM_USE_ASM: $asmMode") }
  if ($asmMode -ne "OFF") { throw "The candidate OpenLibm build mode differs from the reviewed C-only build configuration: $asmMode" }
  $compileDatabase = Join-Path (Split-Path $openLibmLibrary -Parent) "compile_commands.json"
  if (Test-Path -LiteralPath $compileDatabase -PathType Leaf) {
    $compileDatabaseHash = (Get-FileHash -LiteralPath $compileDatabase -Algorithm SHA256).Hash.ToLowerInvariant()
    $provenanceLines.Add("  OpenLibm compile_commands.json SHA-256: $compileDatabaseHash")
    $compileText = Get-Content -LiteralPath $compileDatabase -Raw
    foreach ($flag in @("-ffp-contract=off", "-fno-fast-math", "-fno-rounding-math", "-fno-math-errno", "-fno-builtin", "-m64", "-msse2", "-mfpmath=sse")) {
      if ($compileText.Contains($flag)) { $provenanceLines.Add("  OpenLibm compile option: $flag") }
    }
  }
}
$provenanceLines.Add("")
$provenanceLines.Add("Packaged executable inputs")
$artifactRows = @(
  [pscustomobject]@{ Name = "Desktop Alpha GUI"; Source = $guiSource; BundlePath = "pepepow-desktop-alpha.exe"; Cache = $buildCachePaths["Desktop GUI"] },
  [pscustomobject]@{ Name = "CPU CLI miner"; Source = $cpuMinerSource; BundlePath = "bin\pepepow-live-cpu-miner.exe"; Cache = $buildCachePaths["Native CPU/CUDA miners"] },
  [pscustomobject]@{ Name = "CUDA-capable live miner"; Source = $cudaMinerSource; BundlePath = "bin\pepepow-live-miner.exe"; Cache = $buildCachePaths["Native CPU/CUDA miners"] },
  [pscustomobject]@{ Name = "CUDA search helper"; Source = $cudaEngineSource; BundlePath = "cuda\pepepow-cuda-hoohash-search.exe"; Cache = $buildCachePaths["CUDA helper and digest oracle"] },
  [pscustomobject]@{ Name = "Pinned-Core digest oracle"; Source = $cpuOracleSource; BundlePath = "cuda\pepepow-hoohash-digest-core-oracle.exe"; Cache = $buildCachePaths["CUDA helper and digest oracle"] }
)
foreach ($artifact in $artifactRows) {
  $artifactHash = (Get-FileHash -LiteralPath $artifact.Source -Algorithm SHA256).Hash.ToLowerInvariant()
  $artifactSize = (Get-Item -LiteralPath $artifact.Source).Length
  $cacheHash = (Get-FileHash -LiteralPath $artifact.Cache -Algorithm SHA256).Hash.ToLowerInvariant()
  $provenanceLines.Add("  $($artifact.Name): $($artifact.BundlePath) | SHA-256 $artifactHash | $artifactSize bytes | CMakeCache SHA-256 $cacheHash")
}
$provenanceLines.Add("")
$provenanceLines.Add("Windows OpenLibm link-member evidence")
$provenanceLines.Add("  Link maps were generated by diagnostic re-links using the recorded target object inputs and link settings with map output enabled. Their output binaries are not the packaged executable files; hashes above identify the package inputs.")
foreach ($mapName in @("pepepow-live-cpu-miner.map", "pepepow-live-miner.map", "pepepow-hoohash-digest-core-oracle.map")) {
  $mapPath = Join-Path $openLibmMapRoot $mapName
  $mapHash = (Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant()
  $mapText = Get-Content -LiteralPath $mapPath -Raw
  $members = @([regex]::Matches($mapText, 'libopenlibm\.a\(([^)]+)\)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
  if ($members.Count -eq 0) { throw "OpenLibm link map contains no libopenlibm archive members: $mapName" }
  $provenanceLines.Add("  $mapName SHA-256 $mapHash; selected archive members: $($members -join ', ')")
}
$provenanceLines.Add("")
$provenanceLines.Add("Runtime scope")
$provenanceLines.Add("  MSYS2 DLL package versions, declared license metadata, hashes, and copied license texts are listed in THIRD-PARTY-DLLS.txt and THIRD-PARTY-LICENSES/.")
$provenanceLines.Add("  The Qt 6.12.0 package-owned SPDX file is included as reference evidence; exact applicability to each staged module remains a package-specific review item.")
$qtSbomBundlePath = Join-Path (Join-Path $licenseRoot "mingw-w64-ucrt-x86_64-qt6-base") "qtbase-6.12.0.spdx"
$qtSbomHash = (Get-FileHash -LiteralPath $qtSbomBundlePath -Algorithm SHA256).Hash.ToLowerInvariant()
$provenanceLines.Add("  Bundled Qt SPDX reference SHA-256: $qtSbomHash")
$provenanceLines.Add("  LICENSE-REVIEW.txt records unresolved obligations; candidate delivery remains pending exact-package review.")
$provenanceLines.Add("  Microsoft Visual C++ runtime files, Windows UCRT/system DLLs, NVIDIA driver files, and the CUDA Toolkit are not bundled.")
$provenanceLines.Add("  This is an inventory and provenance record, not legal clearance or formal acceptance.")
Set-Content -LiteralPath (Join-Path $outputPath "BUILD-PROVENANCE.txt") -Value $provenanceLines -Encoding UTF8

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
the CPU/CUDA CLI programs, and cuda/ contains the engine and CPU oracle. A Microsoft
Visual C++ v14 x64 Redistributable at least as recent as the build tools and Windows
10/11 x64 are prerequisites; no Microsoft runtime DLLs are bundled. CUDA requires a
compatible installed NVIDIA display driver (which supplies nvcuda.dll and the hybrid
runtime); no CUDA Toolkit installation or Toolkit PATH entry is required.

Source commit at packaging: $sourceSha
Bundle tooling commit: $bundleToolSha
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
engine, CPU digest oracle, required application DLLs, source/build provenance,
third-party DLL provenance, license texts, an SPDX inventory, and per-file
SHA-256 checksums. LICENSE-REVIEW.txt lists package-specific items still open;
this candidate is not delivery-cleared. The target system must meet
RUNTIME-REQUIREMENTS.txt. The local test guide is OWNER-TESTING.txt.

Build source commit: $sourceSha
Bundle tooling commit: $bundleToolSha
"@
Set-Content -LiteralPath (Join-Path $outputPath "README.txt") -Value $bundleReadme -Encoding UTF8

function New-OwnerAlphaSbom {
function ConvertTo-SpdxId([string]$Value) {
  $safe = [regex]::Replace($Value, '[^A-Za-z0-9.-]', '-')
  if ($safe -notmatch '^[A-Za-z0-9]') { $safe = "Item-$safe" }
  return "SPDXRef-$safe"
}
$sbomPath = Join-Path $outputPath "SBOM.spdx"
$documentId = "SPDXRef-DOCUMENT"
$applicationId = "SPDXRef-Package-PEPEPOW-Desktop-Alpha"
$sbomLines = [System.Collections.Generic.List[string]]::new()
$sbomLines.Add("SPDXVersion: SPDX-2.3")
$sbomLines.Add("DataLicense: CC0-1.0")
$sbomLines.Add("SPDXID: $documentId")
$sbomLines.Add("DocumentName: PEPEPOW-Miner-Desktop-Alpha-v$BundleVersion")
$sbomLines.Add("DocumentNamespace: https://pepepow-miner.invalid/spdx/v$BundleVersion/$([Guid]::NewGuid().ToString())")
$sbomLines.Add("Creator: Tool: PEPEPOW Windows Owner Bundle Builder")
$sbomLines.Add("Created: $([DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ'))")
$sbomLines.Add("CreatorComment: <text>Inventory only. License conclusions are NOASSERTION; exact package-manager license metadata and copied texts are listed in THIRD-PARTY-DLLS.txt and THIRD-PARTY-LICENSES/. This SPDX document excludes itself and SHA256SUMS.txt to avoid self-referential hashes; the checksum manifest covers this SBOM.</text>")
$sbomLines.Add("")
$sbomLines.Add("PackageName: PEPEPOW Miner Desktop Alpha")
$sbomLines.Add("SPDXID: $applicationId")
$sbomLines.Add("PackageVersion: $BundleVersion")
$sbomLines.Add("PackageDownloadLocation: NOASSERTION")
$sbomLines.Add("FilesAnalyzed: false")
$sbomLines.Add("PackageLicenseConcluded: NOASSERTION")
$sbomLines.Add("PackageLicenseDeclared: NOASSERTION")
$sbomLines.Add("PackageCopyrightText: NOASSERTION")
$sbomLines.Add("PrimaryPackagePurpose: APPLICATION")
$sbomLines.Add("PackageComment: <text>Private local Owner candidate. No project-wide license is asserted by this inventory.</text>")
$sbomLines.Add("")
$packageIdByName = @{}
$packageFileIds = @{}
foreach ($group in ($dllRecords | Group-Object Package)) {
  $record = $group.Group[0]
  $packageId = ConvertTo-SpdxId ("Runtime-" + $record.Package)
  $packageIdByName[$record.Package] = $packageId
  $packageFileIds[$record.Package] = [System.Collections.Generic.List[string]]::new()
  $downloadLocation = if ($record.Url) { $record.Url } else { "NOASSERTION" }
  $sbomLines.Add("PackageName: $($record.Package)")
  $sbomLines.Add("SPDXID: $packageId")
  $sbomLines.Add("PackageVersion: $($record.Version)")
  $sbomLines.Add("PackageDownloadLocation: $downloadLocation")
  $sbomLines.Add("FilesAnalyzed: false")
  $sbomLines.Add("PackageLicenseConcluded: NOASSERTION")
  $sbomLines.Add("PackageLicenseDeclared: NOASSERTION")
  $sbomLines.Add("PackageCopyrightText: NOASSERTION")
  $sbomLines.Add("PackageComment: <text>Exact package-manager license declaration is recorded in THIRD-PARTY-DLLS.txt. No per-package license conclusion has been made.</text>")
  $sbomLines.Add("")
}
$externalRuntimePackages = @(
  [pscustomobject]@{ Name = "Microsoft Visual C++ v14 x64 Redistributable"; Id = "SPDXRef-Package-Microsoft-VC14-x64"; Version = "14.44 or later; external prerequisite"; Url = "https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-170" },
  [pscustomobject]@{ Name = "Microsoft Windows 10/11 x64 and Universal C Runtime"; Id = "SPDXRef-Package-Windows-UCRT"; Version = "host supplied"; Url = "NOASSERTION" },
  [pscustomobject]@{ Name = "NVIDIA display driver and hybrid CUDA runtime"; Id = "SPDXRef-Package-NVIDIA-Driver"; Version = "host supplied"; Url = "NOASSERTION" }
)
foreach ($external in $externalRuntimePackages) {
  $sbomLines.Add("PackageName: $($external.Name)")
  $sbomLines.Add("SPDXID: $($external.Id)")
  $sbomLines.Add("PackageVersion: $($external.Version)")
  $sbomLines.Add("PackageDownloadLocation: $($external.Url)")
  $sbomLines.Add("FilesAnalyzed: false")
  $sbomLines.Add("PackageLicenseConcluded: NOASSERTION")
  $sbomLines.Add("PackageLicenseDeclared: NOASSERTION")
  $sbomLines.Add("PackageCopyrightText: NOASSERTION")
  $sbomLines.Add("PackageComment: <text>External target-system prerequisite; not bundled.</text>")
  $sbomLines.Add("")
}
$bundleFiles = @(Get-ChildItem -LiteralPath $outputPath -File -Recurse | Where-Object {
  $_.FullName -ne $sbomPath -and $_.Name -ne "SHA256SUMS.txt"
})
$fileIdByPath = @{}
foreach ($file in $bundleFiles | Sort-Object FullName) {
  $relative = $file.FullName.Substring($outputPath.Length).TrimStart('\').Replace('\', '/')
  $pathHash = [BitConverter]::ToString(([System.Security.Cryptography.SHA256]::Create()).ComputeHash([System.Text.Encoding]::UTF8.GetBytes($relative))).Replace('-', '').ToLowerInvariant().Substring(0, 20)
  $fileId = "SPDXRef-File-$pathHash"
  $fileIdByPath[$relative] = $fileId
  $fileType = if ($file.Extension -in @(".exe", ".dll")) { "BINARY" } else { "OTHER" }
  $fileHash = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
  $sbomLines.Add("FileName: ./$relative")
  $sbomLines.Add("SPDXID: $fileId")
  $sbomLines.Add("FileType: $fileType")
  $sbomLines.Add("FileChecksum: SHA256: $fileHash")
  $sbomLines.Add("LicenseConcluded: NOASSERTION")
  $sbomLines.Add("LicenseInfoInFile: NOASSERTION")
  $sbomLines.Add("FileCopyrightText: NOASSERTION")
  $sbomLines.Add("")
}
$sbomLines.Add("Relationship: $documentId DESCRIBES $applicationId")
foreach ($file in $bundleFiles) {
  $relative = $file.FullName.Substring($outputPath.Length).TrimStart('\').Replace('\', '/')
  $fileId = $fileIdByPath[$relative]
  $sbomLines.Add("Relationship: $applicationId CONTAINS $fileId")
  $dllRecord = $dllRecords | Where-Object { $_.Path.Replace('\', '/') -eq $relative } | Select-Object -First 1
  if ($null -ne $dllRecord) {
    $packageId = $packageIdByName[$dllRecord.Package]
    $sbomLines.Add("Relationship: $packageId CONTAINS $fileId")
  }
}
foreach ($external in $externalRuntimePackages) {
  $sbomLines.Add("Relationship: $applicationId DEPENDS_ON $($external.Id)")
}
Set-Content -LiteralPath $sbomPath -Value $sbomLines -Encoding UTF8
}

$requiredRelativePaths = @(
  "README.txt", "pepepow-desktop-alpha.exe", "Qt6Core.dll", "Qt6Gui.dll", "Qt6Widgets.dll",
  "platforms\qwindows.dll", "libgcc_s_seh-1.dll", "libstdc++-6.dll",
  "bin\pepepow-live-cpu-miner.exe", "bin\pepepow-live-miner.exe",
  "bin\libcrypto-4-x64.dll", "cuda\pepepow-cuda-hoohash-search.exe",
  "cuda\pepepow-hoohash-digest-core-oracle.exe", "RUNTIME-REQUIREMENTS.txt",
  "BUILD-PROVENANCE.txt", "SBOM.spdx", "LICENSE-REVIEW.txt",
  "THIRD-PARTY-LICENSES\OpenLibm\LICENSE.md",
  "THIRD-PARTY-LICENSES\pinned-core-sources\PePe-core-COPYING.txt",
  "THIRD-PARTY-LICENSES\BLAKE3-1.5.1\LICENSE"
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
New-OwnerAlphaSbom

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
