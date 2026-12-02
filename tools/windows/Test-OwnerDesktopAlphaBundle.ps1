param(
  [Parameter(Mandatory = $true)]
  [string]$BundleDirectory,
  [string]$Objdump = "D:\Dev\msys64\ucrt64\bin\objdump.exe",
  [switch]$CudaDeviceSmoke,
  [switch]$RelocationSmoke
)

$ErrorActionPreference = "Stop"
$bundle = [System.IO.Path]::GetFullPath($BundleDirectory)
if (-not (Test-Path -LiteralPath $bundle -PathType Container)) {
  throw "Bundle directory does not exist: $bundle"
}
if (-not (Test-Path -LiteralPath $Objdump -PathType Leaf)) {
  throw "GNU objdump was not found: $Objdump"
}

$systemDirectory = Join-Path $env:WINDIR "System32"
$systemDllNames = [System.Collections.Generic.HashSet[string]]::new(
  [System.StringComparer]::OrdinalIgnoreCase)
foreach ($file in Get-ChildItem -LiteralPath $systemDirectory -File) {
  $systemDllNames.Add($file.Name) | Out-Null
}
$modules = @(Get-ChildItem -LiteralPath $bundle -File -Recurse |
  Where-Object { $_.Extension -in @(".exe", ".dll") })
if ($modules.Count -eq 0) { throw "No EXE or DLL files found under $bundle" }
$allowedExtensions = @(".exe", ".dll", ".txt", ".cmd", ".spdx")
$unexpectedFiles = @(Get-ChildItem -LiteralPath $bundle -File -Recurse | Where-Object {
  $relative = $_.FullName.Substring($bundle.Length).TrimStart('\')
  if ($relative.StartsWith("THIRD-PARTY-LICENSES\", [System.StringComparison]::OrdinalIgnoreCase)) {
    $leaf = $_.Name
    $extension = $_.Extension.ToLowerInvariant()
    $extension -notin @(".txt", ".md", ".ijg", ".runtime", ".lib", ".spdx", ".patch") -and
    $leaf -notmatch '^(LICENSE|LICENCE|COPYING|COPYRIGHT|NOTICE|README)([._-].*|[0-9].*)?$'
  } else {
    $_.Extension.ToLowerInvariant() -notin $allowedExtensions
  }
})
if ($unexpectedFiles.Count -gt 0) {
  throw "Unexpected developer/build files in bundle: $($unexpectedFiles.Name -join ', ')"
}

$byName = @{}
foreach ($group in ($modules | Group-Object { $_.Name.ToLowerInvariant() })) {
  $hashes = @($group.Group | ForEach-Object {
    (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
  } | Sort-Object -Unique)
  if ($hashes.Count -gt 1) {
    throw "Conflicting same-name DLL/EXE copies in bundle: $($group.Name)"
  }
  $byName[$group.Name] = @($group.Group)
}

$unresolved = [System.Collections.Generic.List[string]]::new()
$queue = [System.Collections.Generic.Queue[System.IO.FileInfo]]::new()
foreach ($module in $modules) { $queue.Enqueue($module) }
$visited = [System.Collections.Generic.HashSet[string]]::new(
  [System.StringComparer]::OrdinalIgnoreCase)
while ($queue.Count -gt 0) {
  $module = $queue.Dequeue()
  if (-not $visited.Add($module.FullName)) { continue }
  $format = & $Objdump -f $module.FullName 2>$null
  if ($LASTEXITCODE -ne 0 -or ($format -join "`n") -notmatch 'file format pei-x86-64') {
    throw "Not a readable x64 Windows PE module: $($module.FullName)"
  }
  $imports = & $Objdump -p $module.FullName 2>$null
  if ($LASTEXITCODE -ne 0) { throw "Could not read imports: $($module.FullName)" }
  foreach ($line in $imports) {
    if ($line -notmatch 'DLL Name:\s*(.+)$') { continue }
    $name = $Matches[1].Trim()
    if ($name.StartsWith("api-ms-win-", [System.StringComparison]::OrdinalIgnoreCase) -or
        $name.StartsWith("ext-ms-win-", [System.StringComparison]::OrdinalIgnoreCase)) { continue }
    if ($byName.ContainsKey($name.ToLowerInvariant())) {
      $queue.Enqueue($byName[$name.ToLowerInvariant()][0])
      continue
    }
    if ($systemDllNames.Contains($name)) { continue }
    $unresolved.Add("$($module.FullName.Substring($bundle.Length).TrimStart('\')) -> $name")
  }
}
if ($unresolved.Count -gt 0) {
  throw "Unresolved PE imports:`n$($unresolved -join "`n")"
}

$required = @(
  "pepepow-desktop-alpha.exe", "libpng16-16.dll", "Qt6Core.dll", "Qt6Gui.dll",
  "Qt6Widgets.dll", "platforms\qwindows.dll", "platforms\qoffscreen.dll",
  "imageformats\qjpeg.dll",
  "bin\pepepow-live-cpu-miner.exe", "bin\pepepow-live-miner.exe",
  "cuda\pepepow-cuda-hoohash-search.exe", "cuda\pepepow-hoohash-digest-core-oracle.exe",
  "README.txt", "OWNER-TESTING.txt", "THIRD-PARTY-DLLS.txt", "RUNTIME-REQUIREMENTS.txt",
  "BUILD-PROVENANCE.txt", "SBOM.spdx", "LICENSE-REVIEW.txt",
  "THIRD-PARTY-LICENSES\OpenLibm\LICENSE.md",
  "THIRD-PARTY-LICENSES\pinned-core-sources\PePe-core-COPYING.txt",
  "THIRD-PARTY-LICENSES\BLAKE3-1.5.1\LICENSE", "SHA256SUMS.txt",
  "THIRD-PARTY-LICENSES\mingw-w64-ucrt-x86_64-qt6-base\qtbase-6.12.0.spdx",
  "THIRD-PARTY-LICENSES\mingw-w64-ucrt-x86_64-libgcc\libgcc\COPYING3",
  "THIRD-PARTY-LICENSES\mingw-w64-ucrt-x86_64-libgcc\libgcc\COPYING.RUNTIME",
  "THIRD-PARTY-LICENSES\mingw-w64-ucrt-x86_64-libstdc++\libstdc++\COPYING3",
  "THIRD-PARTY-LICENSES\mingw-w64-ucrt-x86_64-libstdc++\libstdc++\COPYING.RUNTIME",
  "Start-OwnerDesktopAlpha.cmd"
)
foreach ($relative in $required) {
  if (-not (Test-Path -LiteralPath (Join-Path $bundle $relative) -PathType Leaf)) {
    throw "Required bundle file is missing: $relative"
  }
}

foreach ($name in @("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")) {
  if (Test-Path -LiteralPath (Join-Path $bundle "cuda\$name") -PathType Leaf) {
    throw "Microsoft CRT DLLs must remain an external prerequisite, not be copied from System32 into the bundle: $name"
  }
  $hostRuntime = Join-Path $systemDirectory $name
  if (-not (Test-Path -LiteralPath $hostRuntime -PathType Leaf)) {
    throw "The target host is missing the required Microsoft Visual C++ v14 x64 runtime: $name"
  }
}
$runtimeVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo((Join-Path $systemDirectory "vcruntime140.dll")).FileVersion
if ([version]$runtimeVersion -lt [version]"14.44.0.0") {
  throw "The installed Microsoft Visual C++ runtime $runtimeVersion is older than the build-toolchain minimum 14.44."
}

$manifest = Join-Path $bundle "SHA256SUMS.txt"
$manifestPaths = [System.Collections.Generic.HashSet[string]]::new(
  [System.StringComparer]::OrdinalIgnoreCase)
foreach ($line in Get-Content -LiteralPath $manifest) {
  if ($line -notmatch '^([0-9a-f]{64})  (.+)$') { throw "Invalid SHA256SUMS entry: $line" }
  $relativePath = $Matches[2]
  if (-not $manifestPaths.Add($relativePath)) { throw "Duplicate SHA256SUMS path: $relativePath" }
  $path = Join-Path $bundle $relativePath
  if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Manifest file is missing: $relativePath" }
  $actual = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
  if ($actual -ne $Matches[1]) { throw "SHA-256 mismatch: $relativePath" }
}
$actualPaths = @(Get-ChildItem -LiteralPath $bundle -File -Recurse |
  Where-Object { $_.FullName -ne $manifest } |
  ForEach-Object { $_.FullName.Substring($bundle.Length).TrimStart('\') })
if ($actualPaths.Count -ne $manifestPaths.Count -or
    @($actualPaths | Where-Object { -not $manifestPaths.Contains($_) }).Count -gt 0) {
  throw "SHA256SUMS does not cover the exact bundle file set"
}

$dllInventory = Get-Content -LiteralPath (Join-Path $bundle "THIRD-PARTY-DLLS.txt") -Raw
foreach ($dll in Get-ChildItem -LiteralPath $bundle -File -Recurse -Filter "*.dll") {
  $relative = $dll.FullName.Substring($bundle.Length).TrimStart('\')
  if ($dllInventory -notmatch [regex]::Escape("$relative | SHA256 ")) {
    throw "DLL source/version/license inventory entry is missing: $relative"
  }
}
if ((Get-ChildItem -LiteralPath (Join-Path $bundle "THIRD-PARTY-LICENSES") -File -Recurse).Count -eq 0) {
  throw "No third-party license texts were bundled"
}
$spdx = Get-Content -LiteralPath (Join-Path $bundle "SBOM.spdx") -Raw
if ($spdx -notmatch 'SPDXVersion: SPDX-2\.3' -or $spdx -notmatch 'PackageLicenseDeclared: NOASSERTION') {
  throw "SBOM.spdx is missing SPDX 2.3 metadata or the explicit no-conclusion license status."
}
foreach ($file in Get-ChildItem -LiteralPath $bundle -File -Recurse | Where-Object {
    $_.Name -notin @("SBOM.spdx", "SHA256SUMS.txt")
  }) {
  $relative = $file.FullName.Substring($bundle.Length).TrimStart('\').Replace('\', '/')
  if ($spdx -notmatch [regex]::Escape("FileName: ./$relative")) {
    throw "SPDX inventory omits a staged file: $relative"
  }
}

# Detect local source/build paths accidentally embedded in bundle files.
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\.."))
$forbiddenMarkers = @(
  $repoRoot,
  "D:\Dev\msys64",
  "D:\Dev\pepepow-cuda-toolkit-13.3.1-overlay"
)
foreach ($file in Get-ChildItem -LiteralPath $bundle -File -Recurse) {
  $ascii = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($file.FullName))
  foreach ($marker in $forbiddenMarkers) {
    if ($ascii.IndexOf($marker, [System.StringComparison]::OrdinalIgnoreCase) -ge 0) {
      throw "A developer-specific absolute path is embedded in bundle file: $($file.Name)"
    }
  }
}

$cleanPath = @($bundle, (Join-Path $bundle "bin"), (Join-Path $bundle "cuda"),
  $systemDirectory, $env:WINDIR) -join ';'
function ConvertTo-WindowsCommandLineArgument([string]$Value) {
  if ($Value.Length -gt 0 -and $Value -notmatch '[\s"]') { return $Value }
  $builder = [System.Text.StringBuilder]::new()
  [void]$builder.Append('"')
  $backslashes = 0
  foreach ($character in $Value.ToCharArray()) {
    if ($character -eq '\') {
      $backslashes++
      continue
    }
    if ($character -eq '"') {
      [void]$builder.Append('\', (2 * $backslashes) + 1)
      [void]$builder.Append('"')
      $backslashes = 0
      continue
    }
    if ($backslashes -gt 0) {
      [void]$builder.Append('\', $backslashes)
      $backslashes = 0
    }
    [void]$builder.Append($character)
  }
  if ($backslashes -gt 0) { [void]$builder.Append('\', 2 * $backslashes) }
  [void]$builder.Append('"')
  return $builder.ToString()
}

function Invoke-CleanPathSmoke([string]$Executable, [string[]]$Arguments, [int]$ExpectedExitCode,
                               [string]$ExpectedText, [string]$ScaleFactor = "",
                               [switch]$Offscreen) {
  $start = [System.Diagnostics.ProcessStartInfo]::new()
  $start.FileName = Join-Path $bundle $Executable
  $start.WorkingDirectory = $bundle
  $start.UseShellExecute = $false
  $start.CreateNoWindow = $true
  $start.RedirectStandardOutput = $true
  $start.RedirectStandardError = $true
  $start.EnvironmentVariables["PATH"] = $cleanPath
  if ($Offscreen) { $start.EnvironmentVariables["QT_QPA_PLATFORM"] = "offscreen" }
  if (-not [string]::IsNullOrWhiteSpace($ScaleFactor)) {
    $start.EnvironmentVariables["QT_SCALE_FACTOR"] = $ScaleFactor
  }
  $start.EnvironmentVariables.Remove("PEPEPOW_TEST_LOGIN") | Out-Null
  $start.Arguments = (@($Arguments | ForEach-Object {
    ConvertTo-WindowsCommandLineArgument $_
  }) -join " ")
  $process = [System.Diagnostics.Process]::new()
  $process.StartInfo = $start
  if (-not $process.Start()) { throw "Could not start $Executable" }
  $stdoutTask = $process.StandardOutput.ReadToEndAsync()
  $stderrTask = $process.StandardError.ReadToEndAsync()
  if (-not $process.WaitForExit(15000)) {
    $taskkill = Join-Path $env:WINDIR "System32\taskkill.exe"
    & $taskkill /PID $process.Id /T /F | Out-Null
    if (-not $process.HasExited) { $process.Kill() }
    throw "Clean-PATH smoke timed out: $Executable"
  }
  $output = $stdoutTask.Result + $stderrTask.Result
  if ($process.ExitCode -ne $ExpectedExitCode) {
    throw "$Executable exit $($process.ExitCode), expected $ExpectedExitCode. Output: $output"
  }
  if ($output -notmatch $ExpectedText) { throw "$Executable output did not include '$ExpectedText'" }
  Write-Output "PASS clean PATH process load: $Executable (exit $($process.ExitCode))"
}

# These commands only run local settings/UI checks, request CLI help, or reject
# intentionally incomplete CUDA-engine arguments. They never contact a pool.
Invoke-CleanPathSmoke "pepepow-desktop-alpha.exe" @("--self-test-settings") 0 "" -Offscreen
foreach ($scaleFactor in @("1.0", "1.25", "1.5", "1.75", "2.0")) {
  Invoke-CleanPathSmoke "pepepow-desktop-alpha.exe" `
    @("--self-test-layout", "--self-test-en") 0 "" -ScaleFactor $scaleFactor -Offscreen
  Invoke-CleanPathSmoke "pepepow-desktop-alpha.exe" `
    @("--self-test-layout", "--self-test-zh") 0 "" -ScaleFactor $scaleFactor -Offscreen
}
Invoke-CleanPathSmoke "pepepow-desktop-alpha.exe" `
  @("--self-test-telemetry", "--self-test-en") 0 "" -Offscreen
Invoke-CleanPathSmoke "pepepow-desktop-alpha.exe" `
  @("--self-test-telemetry", "--self-test-zh") 0 "" -Offscreen
Invoke-CleanPathSmoke "bin\pepepow-live-cpu-miner.exe" @("--help") 0 "Usage:"
Invoke-CleanPathSmoke "bin\pepepow-live-miner.exe" @("--help") 0 "Usage:"
Invoke-CleanPathSmoke "cuda\pepepow-cuda-hoohash-search.exe" @() 64 "invalid_arguments"
Invoke-CleanPathSmoke "cuda\pepepow-hoohash-digest-core-oracle.exe" @() 64 "usage: oracle"
if ($CudaDeviceSmoke) {
  $cancelFile = Join-Path ([System.IO.Path]::GetTempPath()) `
    ("pepepow-owner-alpha-cuda-smoke-" + [Guid]::NewGuid().ToString("N") + ".cancel")
  $cudaEngineArguments = @(
    "--header-hex", ("00" * 80),
    "--nonce-start", "0",
    "--nonce-count", "1",
    "--target-hex", ("ff" * 32),
    "--batch-size", "1",
    "--timeout-ms", "5000",
    "--cpu-oracle", (Join-Path $bundle "cuda\pepepow-hoohash-digest-core-oracle.exe"),
    "--cancel-file", $cancelFile
  )
  Invoke-CleanPathSmoke "cuda\pepepow-cuda-hoohash-search.exe" $cudaEngineArguments 0 `
    '(?s)"status":"ok".*"cpu_recheck":"pinned_core_full_digest_and_target".*"device":\{"index":\d+,"name":"[^"]+"'
  Write-Output "PASS one-nonce NVIDIA device initialization and full CPU digest recheck; no pool/network operation"
}

Write-Output "PASS recursive x64 PE import closure: $($modules.Count) EXE/DLL files"
Write-Output "PASS manifest SHA-256: $((Get-Content -LiteralPath $manifest).Count) files"
Write-Output "PASS packaged GUI settings/defaults/chart/privacy smoke under clean PATH; no mining or network operation"
if ($RelocationSmoke) {
  $buildDirectory = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\build"))
  $buildPrefix = $buildDirectory.TrimEnd('\') + '\'
  $relocationDirectory = Join-Path $buildDirectory `
    ("v014-reloc-" + [Guid]::NewGuid().ToString("N"))
  $relocationDirectory = [System.IO.Path]::GetFullPath($relocationDirectory)
  if (-not $relocationDirectory.StartsWith($buildPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Relocation smoke destination escaped the ignored build directory: $relocationDirectory"
  }
  if (Test-Path -LiteralPath $relocationDirectory) {
    throw "Refusing to overwrite relocation smoke destination: $relocationDirectory"
  }
  Copy-Item -LiteralPath $bundle -Destination $relocationDirectory -Recurse
  & $PSCommandPath -BundleDirectory $relocationDirectory -Objdump $Objdump
  if ($LASTEXITCODE -ne 0) { throw "Relocated bundle smoke failed with exit code $LASTEXITCODE" }
  Write-Output "PASS bundle relocation to $relocationDirectory"
}
