param(
  [Parameter(Mandatory = $true)][string]$Output,
  [ValidateRange(1, 60)][int]$Samples = 10,
  [ValidateRange(500, 5000)][int]$IntervalMs = 1000
)

# Read-only host observations. No process control or GPU workload is issued.
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\build'))
$destination = [IO.Path]::GetFullPath($Output)
if (-not $destination.StartsWith($root + [IO.Path]::DirectorySeparatorChar,
      [StringComparison]::OrdinalIgnoreCase) -or (Test-Path -LiteralPath $destination)) {
  throw 'Output must be a new file under the repository build directory.'
}
$smi = (Get-Command nvidia-smi -ErrorAction Stop).Source
function Invoke-NvidiaReadOnly([string[]]$Arguments) {
  try {
    $lines = @(& $smi @Arguments 2>&1 | ForEach-Object { $_.ToString() })
    return @{ exit_code = $LASTEXITCODE; lines = $lines; error = $null }
  } catch { return @{ exit_code = $null; lines = @(); error = $_.Exception.Message } }
}
function Get-PidFromInstance([string]$Name) {
  if ($Name -match '(?:^|_)pid_(\d+)(?:_|$)') { return [int]$Matches[1] }
  return $null
}
$records = [Collections.Generic.List[object]]::new()
for ($index = 0; $index -lt $Samples; $index++) {
  $errors = [Collections.Generic.List[object]]::new()
  $stamp = [DateTime]::UtcNow.ToString('o')
  $compute = Invoke-NvidiaReadOnly @('--query-compute-apps=pid,process_name,used_gpu_memory', '--format=csv,noheader,nounits')
  $pids = Invoke-NvidiaReadOnly @('-q', '-d', 'PIDS')
  $gpu = Invoke-NvidiaReadOnly @('--query-gpu=uuid,name,utilization.gpu,temperature.gpu,power.draw,memory.used', '--format=csv,noheader,nounits')
  $engines = @(); $memory = @(); $processes = @(); $services = @()
  try { $engines = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine |
      Where-Object { $_.UtilizationPercentage -gt 0 } |
      ForEach-Object { @{ pid = Get-PidFromInstance $_.Name; instance = $_.Name; utilization_percent = $_.UtilizationPercentage } })
  } catch { $errors.Add(@{ query = 'GPU Engine'; error = $_.Exception.Message }) }
  try { $memory = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory |
      ForEach-Object { @{ pid = Get-PidFromInstance $_.Name; instance = $_.Name;
        dedicated_bytes = $_.DedicatedUsage; shared_bytes = $_.SharedUsage } })
  } catch { $errors.Add(@{ query = 'GPU Process Memory'; error = $_.Exception.Message }) }
  $ids = [Collections.Generic.HashSet[int]]::new()
  foreach ($line in $pids.lines) {
    if ($line -match 'Process ID\s*:\s*(\d+)') { [void]$ids.Add([int]$Matches[1]) }
  }
  foreach ($line in $compute.lines) {
    if ($line -match '^\s*(\d+)\s*,') { [void]$ids.Add([int]$Matches[1]) }
  }
  foreach ($entry in @($engines) + @($memory)) {
    if ($null -ne $entry.pid) { [void]$ids.Add([int]$entry.pid) }
  }
  if ($ids.Count -gt 0) {
    $filter = (($ids | ForEach-Object { "ProcessId=$_" }) -join ' OR ')
    try {
      $processes = @(Get-CimInstance Win32_Process -Filter $filter | ForEach-Object {
        $markers = @()
        foreach ($marker in @('edison-ai-service', 'glimmer', 'whisper', 'asr', 'tts', 'llama', 'cuda')) {
          if (($_.ExecutablePath -as [string]) -match [regex]::Escape($marker) -or
              ($_.CommandLine -as [string]) -match [regex]::Escape($marker)) { $markers += $marker }
        }
        @{ pid = [int]$_.ProcessId; name = $_.Name; path = $_.ExecutablePath;
           created_utc = if ($_.CreationDate) { $_.CreationDate.ToUniversalTime().ToString('o') } else { $null };
           identity_status = if ($_.ExecutablePath -and $_.CreationDate) { 'identified' } else { 'partial' };
           workload_markers = $markers }
      })
    } catch { $errors.Add(@{ query = 'Win32_Process'; error = $_.Exception.Message }) }
    try {
      $services = @(Get-CimInstance Win32_Service | Where-Object { $ids.Contains([int]$_.ProcessId) } |
        ForEach-Object { @{ pid = [int]$_.ProcessId; name = $_.Name; state = $_.State } })
    } catch { $errors.Add(@{ query = 'Win32_Service'; error = $_.Exception.Message }) }
  }
  $known = @{}; foreach ($process in $processes) { $known[[int]$process.pid] = $true }
  $missing = @($ids | Where-Object { -not $known.ContainsKey([int]$_) })
  $records.Add(@{ observed_utc = $stamp; nvidia_gpu = $gpu; nvidia_compute = $compute;
    nvidia_pids = $pids; gpu_engines_active = $engines; gpu_process_memory = $memory;
    processes = $processes; services = $services; missing_pids = $missing; errors = @($errors) })
  if ($index + 1 -lt $Samples) { Start-Sleep -Milliseconds $IntervalMs }
}
@{ schema = 1; samples = @($records) } | ConvertTo-Json -Depth 12 |
  Set-Content -LiteralPath $destination -Encoding UTF8
