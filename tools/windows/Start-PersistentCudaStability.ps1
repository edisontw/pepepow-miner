[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)]
  [ValidateScript({ Test-Path -LiteralPath $_ -PathType Leaf })]
  [string]$Miner,

  [Parameter(Mandatory = $true)]
  [ValidateScript({ Test-Path -LiteralPath $_ -PathType Leaf })]
  [string]$CudaEngine,

  [Parameter(Mandatory = $true)]
  [ValidateScript({ Test-Path -LiteralPath $_ -PathType Leaf })]
  [string]$CpuOracle,

  [Parameter(Mandatory = $true)]
  [string]$EvidenceRoot,

  [ValidateRange(600, 1800)]
  [int]$DurationSeconds = 600,

  [ValidateRange(1, 10000)]
  [int]$NonceCount = 512,

  [ValidateRange(1, 256)]
  [int]$CudaBatchSize = 128
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
$minerPath = (Resolve-Path -LiteralPath $Miner).Path
$enginePath = (Resolve-Path -LiteralPath $CudaEngine).Path
$oraclePath = (Resolve-Path -LiteralPath $CpuOracle).Path
$pythonCommand = Get-Command python.exe -ErrorAction Stop
$pythonPath = $pythonCommand.Source
$runId = 'persistent-cuda-stability-' + (Get-Date).ToUniversalTime().ToString('yyyyMMddTHHmmssZ') + '-' + [guid]::NewGuid().ToString('N').Substring(0, 8)
$null = New-Item -ItemType Directory -Path $EvidenceRoot -Force
$runDirectory = Join-Path $EvidenceRoot $runId
New-Item -ItemType Directory -Path $runDirectory -Force:$false | Out-Null

$summaryPath = Join-Path $runDirectory 'summary.json'
$eventsPath = Join-Path $runDirectory 'events.jsonl'
$heartbeatPath = Join-Path $runDirectory 'heartbeat.jsonl'
$checkpointPath = Join-Path $runDirectory 'checkpoint.json'
$stdoutPath = Join-Path $runDirectory 'runner.stdout.log'
$stderrPath = Join-Path $runDirectory 'runner.stderr.log'
$launchManifestPath = Join-Path $runDirectory 'launch.json'
$profileScriptPath = Join-Path $repoRoot 'tools\profile_loopback_mining.py'

function ConvertTo-WindowsArgument([string]$Value) {
  $builder = [System.Text.StringBuilder]::new()
  [void]$builder.Append('"')
  $slashes = 0
  foreach ($character in $Value.ToCharArray()) {
    if ($character -eq '\') {
      $slashes++
      continue
    }
    if ($character -eq '"') {
      [void]$builder.Append(('\' * (($slashes * 2) + 1)))
      [void]$builder.Append('"')
    } else {
      [void]$builder.Append(('\' * $slashes))
      [void]$builder.Append($character)
    }
    $slashes = 0
  }
  [void]$builder.Append(('\' * ($slashes * 2)))
  [void]$builder.Append('"')
  return $builder.ToString()
}

$arguments = @(
  '-u', $profileScriptPath,
  '--miner', $minerPath,
  '--device', 'cuda',
  '--seconds', [string]$DurationSeconds,
  '--nonce-count', [string]$NonceCount,
  '--cuda-engine', $enginePath,
  '--cuda-engine-mode', 'persistent',
  '--cpu-oracle', $oraclePath,
  '--cuda-batch-size', [string]$CudaBatchSize,
  '--output', $summaryPath,
  '--events-jsonl', $eventsPath,
  '--heartbeat-jsonl', $heartbeatPath,
  '--checkpoint-json', $checkpointPath,
  '--heartbeat-seconds', '30'
)
$argumentLine = ($arguments | ForEach-Object { ConvertTo-WindowsArgument ([string]$_) }) -join ' '

$launchManifest = [ordered]@{
  state = 'launching'
  run_id = $runId
  created_utc = (Get-Date).ToUniversalTime().ToString('o')
  repository = $repoRoot
  source_head = (& git -C $repoRoot rev-parse HEAD).Trim()
  python = $pythonPath
  miner = $minerPath
  cuda_engine = $enginePath
  cpu_oracle = $oraclePath
  engine_mode = 'persistent'
  seconds = $DurationSeconds
  nonce_count_per_search = $NonceCount
  cuda_batch_size = $CudaBatchSize
  public_pool = $false
  event_log = $eventsPath
  heartbeat_log = $heartbeatPath
  checkpoint = $checkpointPath
  summary = $summaryPath
  process_attributed_vram = 'unavailable if WDDM does not expose it; no device-wide substitution'
}
$launchManifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $launchManifestPath -Encoding utf8

$process = Start-Process -FilePath $pythonPath `
  -ArgumentList $argumentLine `
  -WorkingDirectory $repoRoot `
  -WindowStyle Hidden `
  -PassThru `
  -RedirectStandardOutput $stdoutPath `
  -RedirectStandardError $stderrPath
$launchManifest.state = 'detached'
$launchManifest.process_id = $process.Id
$launchManifest.started_utc = (Get-Date).ToUniversalTime().ToString('o')
$launchManifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $launchManifestPath -Encoding utf8

[pscustomobject]@{
  state = 'detached'
  process_id = $process.Id
  run_directory = $runDirectory
  expected_duration_seconds = $DurationSeconds
  heartbeat = $heartbeatPath
  checkpoint = $checkpointPath
  summary = $summaryPath
} | ConvertTo-Json -Depth 4
