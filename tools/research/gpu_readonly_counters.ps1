# Read-only helper for the audit-only classifier. Inputs are local candidate paths.
$ErrorActionPreference = 'Stop'
[Console]::InputEncoding = [Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$request = [Console]::In.ReadToEnd() | ConvertFrom-Json
$result = @{ observed_utc = [DateTime]::UtcNow.ToString('o'); engine_ok = $false; engine_count = 0
             engines = @(); signatures = @(); errors = @() }
try {
  $wanted = [Collections.Generic.HashSet[int]]::new()
  foreach ($id in $request.pids) { [void]$wanted.Add([int]$id) }
  $allEngines = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine)
  $result.engine_count = $allEngines.Count
  if ($result.engine_count -eq 0) { throw 'No GPU Engine counters returned' }
  $result.engines = @($allEngines |
    Where-Object {
      $_.UtilizationPercentage -gt 0 -or
      ($_.Name -match '^pid_(\d+)_' -and $wanted.Contains([int]$Matches[1]))
    } | ForEach-Object {
      @{ instance = $_.Name; utilization = [int]$_.UtilizationPercentage }
    })
  $result.engine_ok = $true
} catch { $result.errors += "GPU Engine: $($_.Exception.Message)" }
foreach ($path in $request.paths) {
  try {
    $sig = Get-AuthenticodeSignature -LiteralPath $path
    $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
    $result.signatures += @{ path = $path; status = $sig.Status.ToString()
      subject = if ($sig.SignerCertificate) { $sig.SignerCertificate.Subject } else { $null }
      thumbprint = if ($sig.SignerCertificate) { $sig.SignerCertificate.Thumbprint } else { $null }
      sha256 = $hash }
  } catch {
    $result.signatures += @{ path = $path; status = 'Unavailable'; error = $_.Exception.Message }
  }
}
$result | ConvertTo-Json -Depth 8 -Compress
