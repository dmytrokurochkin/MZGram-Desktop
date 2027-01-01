# The whole check of MZGram Desktop with one command. Run it before saying
# that something is ready.
#
#   check.ps1                       tests, all screens light and dark, player
#   check.ps1 -Scene settings,chat  the same, only these screens
#   check.ps1 -Full                 also 150% and 200% in German, and with
#                                   Material 3 disabled
#   check.ps1 -Live                 also real YouTube songs and their sound
#
# The result is in out\dev\check\last (the run before it in ...\previous):
#   report.txt     what passed, what did not and what was not checked at all
#   screens, scales, material_off: the folders shots.ps1 makes
#   *.log          the whole output of each part
# A green result is half of the check: somebody has to look at the pictures.
param(
	[string[]]$Scene = @('all'),
	[switch]$Full,
	[switch]$Live
)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$root = Join-Path $source 'out\dev\check'
$last = Join-Path $root 'last'
$previous = Join-Path $root 'previous'
$Scene = @($Scene -split ',' | Where-Object { $_ })
$watch = [Diagnostics.Stopwatch]::StartNew()
$report = New-Object Collections.Generic.List[string]
$script:failed = $false

New-Item -ItemType Directory -Force $root | Out-Null
if (Test-Path $last) {
	if (Test-Path $previous) { Remove-Item -Recurse -Force $previous }
	Rename-Item $last 'previous'
}
New-Item -ItemType Directory -Force $last | Out-Null

function Add-Result([bool]$good, [string]$name, [string]$text) {
	if (-not $good) { $script:failed = $true }
	$line = '{0}  {1}: {2}' -f $(if ($good) { 'PASS' } else { 'FAIL' }), $name, $text
	$report.Add($line)
	Write-Host "== $line"
}

# Starts a script of this folder, the output goes to a file: several at once
function Start-Script([string]$name, [string]$file, [string]$with) {
	$log = Join-Path $last "$name.log"
	$process = Start-Process powershell -PassThru -WindowStyle Hidden -RedirectStandardOutput $log -RedirectStandardError "$log.err" `
		-ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$(Join-Path $PSScriptRoot $file)`" $with"
	[void]$process.Handle # without it there is no exit code later
	return @{ Name = $name; Process = $process; Log = $log }
}

function Wait-Script($started) {
	$started.Process.WaitForExit()
	$lines = @(Get-Content $started.Log -Encoding UTF8 | Where-Object { "$_".Trim() })
	$good = $started.Process.ExitCode -eq 0
	if (-not $good) { $lines | Select-Object -Last 40 | ForEach-Object { Write-Host $_ } }
	return @{ Good = $good; Last = "$($lines | Select-Object -Last 1)" }
}

$known = @(Get-Content (Join-Path $PSScriptRoot 'known_warnings.txt') | ForEach-Object { ($_ -replace '#.*').Trim() } | Where-Object { $_ })

function Start-Screens([string]$name, [int]$jobs, [string]$with) {
	return Start-Script $name 'shots.ps1' "-NoBuild -Scene $($Scene -join ',') -Jobs $jobs -Out `"$(Join-Path $last $name)`" $with"
}

function Complete-Screens($started) {
	$run = Wait-Script $started
	$target = Join-Path $last $started.Name
	$count = @(Get-ChildItem "$target\*\screenshots\*.png" -ErrorAction SilentlyContinue).Count
	$log = @(Get-ChildItem "$target\*\test_log.txt" -ErrorAction SilentlyContinue | Get-Content -Encoding UTF8)
	$new = @($log | Where-Object { $_ -match 'UI_WARNING: (?:day|night|custom)_(\w+):' -and $Matches[1] -notin $known } | Select-Object -Unique)
	$new | Select-Object -First 40 | ForEach-Object { $report.Add("      $_"); Write-Host $_ }
	Add-Result ($run.Good -and $count -gt 0 -and -not $new) $started.Name "$count pictures, $($new.Count) new warnings, $($run.Last)"
}

$commit = (git -C $source rev-parse --short=10 HEAD)
$changed = @(git -C $source status --porcelain --untracked-files=no | Where-Object { $_ -notmatch 'Telegram/ThirdParty/' })
$report.Add("Commit $commit, branch $(git -C $source branch --show-current), $(if ($changed) { "$($changed.Count) changed file(s) not committed" } else { 'nothing uncommitted' })")
$report.Add('')

$build = Wait-Script (Start-Script 'build' 'build.ps1' '')
Add-Result $build.Good 'build' $build.Last
if ($build.Good) {
	$tests = Wait-Script (Start-Script 'tests' 'build.ps1' '-Tests')
	Add-Result $tests.Good 'tests' $tests.Last
	# Everything below uses its own folders and runs at once, with no more
	# than six clients for the screens altogether: with twelve the processor
	# is full and pictures are taken in the middle of an animation
	$screens = @(if ($Full) {
		Start-Screens 'screens' 2 '-Theme day,night'
		Start-Screens 'scales' 3 '-Theme day -Scale 150,200 -Lang de'
		Start-Screens 'material_off' 1 '-Theme day -NoMaterial'
	} else {
		Start-Screens 'screens' 6 '-Theme day,night'
	})
	$player = Start-Script 'player' 'player_e2e.ps1' '-Mode local -NoBuild'
	if ($Live) {
		$levels = Join-Path $last 'sound.txt'
		$meter = Start-Script 'sound' 'sound_meter.ps1' "-PathPart e2e_live -Out `"$levels`""
		$online = Start-Script 'youtube' 'player_e2e.ps1' '-Mode live -NoBuild'
	}
	$result = Wait-Script $player
	Add-Result $result.Good 'player' $result.Last
	$screens | ForEach-Object { Complete-Screens $_ }
	if ($Live) {
		$result = Wait-Script $online
		Add-Result $result.Good 'youtube' $result.Last
		$result = Wait-Script $meter
		Add-Result $result.Good 'sound' $result.Last
	}
}

$report.Add('')
$report.Add('NOT CHECKED by this run:')
if ($Scene -notcontains 'all') { $report.Add('- all screens but: ' + ($Scene -join ', ')) }
if (-not $Full) { $report.Add('- other scales, long texts, Material 3 disabled (-Full)') }
if (-not $Live) { $report.Add('- real YouTube and sound (-Live)') }
$report.Add('- a real account, a real call between people, how the sound is by ear')
$report.Add('- right-to-left layout; Linux and arm64 (GitHub Actions)')
$report.Add('- the look: open screens\sheet_*.png and compare_*.png and look')
$report.Add('')
$report.Add(('{0} ({1:mm\:ss})' -f $(if ($script:failed) { 'FAIL' } else { 'PASS, now look at the pictures' }), $watch.Elapsed))
Set-Content (Join-Path $last 'report.txt') $report -Encoding UTF8
Write-Host ''
$report | ForEach-Object { Write-Host $_ }
Write-Host (Join-Path $last 'report.txt')
exit [int]$script:failed
