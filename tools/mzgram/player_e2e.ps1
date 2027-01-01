# Safe isolated runner for MZGram Desktop player E2E tests (local or live).
# Never touches the user's real profile or launches MZGram.exe directly.
param(
	[ValidateSet('local', 'live')]
	[string]$Mode = 'local',
	[switch]$NoBuild,
	[int]$Timeout = 180
)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe = Join-Path $source 'out\dev\Debug\MZGram.exe'

if (-not $NoBuild) {
	& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1')
	if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if (-not (Test-Path $exe)) { Write-Host "FAIL: no $exe, run build.ps1"; exit 1 }

$run = Join-Path $source "out\dev\e2e_$Mode"
if (Test-Path $run) { Remove-Item -Recurse -Force $run }
$data = Join-Path $run 'data'
$profile = Join-Path $run 'profile'
foreach ($folder in $data, "$profile\AppData\Roaming", "$profile\AppData\Local\Temp", "$profile\Downloads", "$profile\Desktop") {
	New-Item -ItemType Directory -Force $folder | Out-Null
}
New-Item -ItemType File -Force (Join-Path $data 'testing') | Out-Null

$info = New-Object Diagnostics.ProcessStartInfo $exe, "-testagent -noupdate -many -workdir `"$data`""
$info.UseShellExecute = $false
$info.WorkingDirectory = $data
$values = @{
	USERPROFILE = $profile
	APPDATA = "$profile\AppData\Roaming"
	LOCALAPPDATA = "$profile\AppData\Local"
	TEMP = "$profile\AppData\Local\Temp"
	TMP = "$profile\AppData\Local\Temp"
	TDESKTOP_TEST_WINDOW = 'hidden'
	TDESKTOP_TEST_SCALE = '100'
	TDESKTOP_TEST_EVIDENCE_DIR = $run
	TDESKTOP_TEST_WATCHDOG = "$Timeout"
	MZGRAM_PLAYER_E2E = $Mode
}
foreach ($name in $values.Keys) { $info.EnvironmentVariables[$name] = $values[$name] }

$watch = [Diagnostics.Stopwatch]::StartNew()
$proc = [Diagnostics.Process]::Start($info)
if (-not $proc.WaitForExit(($Timeout + 30) * 1000)) {
	$proc.Kill()
	Write-Host "FAIL: E2E $Mode timed out"
	exit 1
}

$log = Join-Path $run 'test_log.txt'
$lines = if (Test-Path $log) { @(Get-Content $log -Encoding UTF8) } else { @() }
$lines | Where-Object { $_ -match 'TEST_RESULT:|LIVE_YT_|E2E_ENGINE_ERROR:|TEST_COMPLETE|Cannot create children' } |
	ForEach-Object { Write-Host $_ }

$failed = ($lines -match 'TEST_RESULT: FAIL') -or (-not ($lines -match 'TEST_COMPLETE'))
if ($failed) {
	Write-Host "FAIL: E2E $Mode failed (exit $($proc.ExitCode), log: $log)"
	$lines | Select-Object -Last 20 | ForEach-Object { Write-Host "  $_" }
	exit 1
}
Write-Host ("OK: E2E {0} ({1:mm\:ss})" -f $Mode, $watch.Elapsed)
exit 0
