# Pictures of the real MZGram Desktop screens: made-up chats, no login, no
# network, no window on the screen. The client in daily use is not touched.
#
#   shots.ps1                              every screen, light and dark, 100%
#   shots.ps1 -Scene settings,chat         only these screens
#   shots.ps1 -Theme night -Scale 100,150,200 -Lang de
#   shots.ps1 -Theme custom                a theme made by a user
#   shots.ps1 -NoBuild                     do not build first
#   shots.ps1 -NoMaterial                  take shots with Material 3 disabled
#   shots.ps1 -List                        names of the screens
#   shots.ps1 -Jobs 3 -Out folder          fewer clients at once, another folder
#
# The result is in out\dev\shots\last (the run before it in ...\previous):
#   sheet_<theme>_<scale>_<n>.png  nine screens on a page, to look through all
#   compare_<theme>_<screen>.png the screen next to the same one of the mobile
#                                app, the design standard (only where the
#                                pictures of the mobile app are on this PC)
#   <theme>_<scale>\screenshots\*.png    each screen in full size
#   <theme>_<scale>\screenshots\*.txt    position and size of each widget, in px at 100%
# Screens are described in Telegram\SourceFiles\mzgram\tests\mzgram_ui_scenes*.cpp.
param(
	[string[]]$Scene = @('all'),
	[string[]]$Theme = @('day', 'night'),
	[string[]]$Scale = @('100'),
	[string]$Lang = 'en',
	[switch]$NoBuild,
	[switch]$NoMaterial,
	[switch]$List,
	[int]$Timeout = 420,
	[int]$Jobs = 6,
	[string]$Out = ''
)

$ErrorActionPreference = 'Stop'
# "powershell -File" hands over a list as one string
$Scene = @($Scene -split ',' | Where-Object { $_ })
$Theme = @($Theme -split ',' | Where-Object { $_ })
$Scale = @($Scale -split ',' | Where-Object { $_ })
if ($Theme | Where-Object { $_ -notin 'day', 'night', 'custom' }) { Write-Host 'FAIL: -Theme is day, night or custom'; exit 1 }
if ($Scale | Where-Object { $_ -notmatch '^[1-3]\d\d$' }) { Write-Host 'FAIL: -Scale is from 100 to 300'; exit 1 }
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe = Join-Path $source 'out\dev\Debug\MZGram.exe'
$root = Join-Path $source 'out\dev\shots'
$last = if ($Out) { $Out } else { Join-Path $root 'last' }
$previous = Join-Path $root 'previous'

if ($List) {
	Select-String -Path "$source\Telegram\SourceFiles\mzgram\tests\mzgram_ui_scenes*.cpp" -Pattern '^\t+(?:\{ |\w+\()u"(\w+)"_q,' |
		ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -Unique
	'mzgram_1 ... mzgram_8 (pages of Settings > MZGram)'
	exit 0
}
if (-not $NoBuild) {
	& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1')
	if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if (-not (Test-Path $exe)) { Write-Host "FAIL: no $exe, run build.ps1"; exit 1 }

$watch = [Diagnostics.Stopwatch]::StartNew()
New-Item -ItemType Directory -Force $root | Out-Null
if ($Out -and (Test-Path $last)) { Write-Host "FAIL: $last already exists"; exit 1 }
if (Test-Path $last) {
	if (Test-Path $previous) { Remove-Item -Recurse -Force $previous }
	Rename-Item $last 'previous'
}

function Start-Shots([string]$theme, [int]$scale, [int]$part, [int]$parts) {
	$run = Join-Path $last "${theme}_$scale\part$part"
	$data = Join-Path $run 'data'
	$profile = Join-Path $run 'profile'
	foreach ($folder in $data, "$profile\AppData\Roaming", "$profile\AppData\Local\Temp", "$profile\Downloads", "$profile\Desktop") {
		New-Item -ItemType Directory -Force $folder | Out-Null
	}
	# The test harness starts only in a folder marked with this file
	New-Item -ItemType File -Force (Join-Path $data 'testing') | Out-Null
	if ($NoMaterial) {
		$tdata = Join-Path $data 'tdata'
		New-Item -ItemType Directory -Force $tdata | Out-Null
		Set-Content -Path (Join-Path $tdata 'experimental_options.json') -Value '{"mzgram-material-design":false}' -Encoding Ascii
	}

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
		TDESKTOP_TEST_SCALE = "$scale"
		TDESKTOP_TEST_EVIDENCE_DIR = $run
		TDESKTOP_TEST_WATCHDOG = "$Timeout"
		MZGRAM_SCENES = ($Scene -join ',')
		MZGRAM_SCENES_THEME = $theme
		MZGRAM_SCENES_PART = "$part/$parts"
		MZGRAM_SCENES_LANG = $Lang
		MZGRAM_SCENES_VIDEO = (Join-Path $source 'Telegram\ThirdParty\tgcalls\tools\go_sfu\testdata\broadcast\unified_q2_00.mp4')
	}
	foreach ($name in $values.Keys) { $info.EnvironmentVariables[$name] = $values[$name] }
	return @{ Theme = $theme; Scale = $scale; Part = $part; Run = $run; Started = [DateTime]::Now; Process = [Diagnostics.Process]::Start($info) }
}

# Nine screens on a page: with more of them nothing can be made out
function New-Sheet([string]$folder, [string]$theme, [string]$target) {
	Add-Type -AssemblyName System.Drawing
	$all = @(Get-ChildItem $folder -Filter "${theme}_*.png" -ErrorAction SilentlyContinue | Sort-Object Name)
	$width = 620; $height = 560; $page = 0
	for ($from = 0; $from -lt $all.Count; $from += 9) {
		$files = @($all[$from..([Math]::Min($from + 8, $all.Count - 1))])
		$columns = [Math]::Min(3, $files.Count)
		$rows = [Math]::Ceiling($files.Count / $columns)
		$sheet = New-Object Drawing.Bitmap ($columns * $width), ([int]$rows * $height)
		$paint = [Drawing.Graphics]::FromImage($sheet)
		$paint.InterpolationMode = 'HighQualityBicubic'
		$paint.Clear([Drawing.Color]::FromArgb(128, 128, 128))
		$font = New-Object Drawing.Font 'Segoe UI', 12
		for ($i = 0; $i -lt $files.Count; $i++) {
			$x = ($i % $columns) * $width; $y = [Math]::Floor($i / $columns) * $height
			$image = [Drawing.Image]::FromFile($files[$i].FullName)
			$ratio = [Math]::Min([double]1, [Math]::Min([double](($width - 12) / $image.Width), [double](($height - 34) / $image.Height)))
			$paint.DrawString($files[$i].BaseName, $font, [Drawing.Brushes]::White, $x + 6, $y + 3)
			$paint.DrawImage($image, [int]($x + 6), [int]($y + 28), [int]($image.Width * $ratio), [int]($image.Height * $ratio))
			$image.Dispose()
		}
		$paint.Dispose()
		$page++
		$sheet.Save(('{0}_{1:00}.png' -f $target, $page), [Drawing.Imaging.ImageFormat]::Png)
		$sheet.Dispose()
	}
	if ($page) { Write-Host "${target}_01.png ... $page page(s), $($all.Count) screens" }
}

# The mobile screen each desktop one is compared with
$standard = Join-Path (Split-Path $source) '.agents\skills\mzgram-design\references\android-shots'
$pairs = @{
	chats = 'chats'; narrow = 'chats'; search = 'chats'; settings_folders = 'chats'
	chat = 'chat'; group = 'chat'; narrow_chat = 'chat'; menu_message = 'chat'
	settings = 'settings'; menu = 'settings'; profile = 'settings'
	settings_mzgram = 'settings_mzgram'
	settings_chat = 'settings_switches'; settings_notifications = 'settings_switches'
	music = 'music'; music_yt_home = 'music_online'; player = 'player'
}
1..8 | ForEach-Object { $pairs["mzgram_$_"] = 'settings_switches' }
$pairs['mzgram_2_ghost_on'] = 'settings_switches'

function New-Compare([string]$folder, [string]$theme) {
	if (-not (Test-Path $standard)) { return }
	Add-Type -AssemblyName System.Drawing
	foreach ($name in $pairs.Keys) {
		$ours = Join-Path $folder "${theme}_$name.png"
		$mobile = Join-Path $standard "$($pairs[$name]).png"
		if (-not (Test-Path $ours) -or -not (Test-Path $mobile)) { continue }
		$left = [Drawing.Image]::FromFile($mobile)
		$right = [Drawing.Image]::FromFile($ours)
		# 1 dp of the 2.75 density is one pixel, so sizes can be compared
		$width = [int]($left.Width / 2.75); $height = [int]($left.Height / 2.75)
		$sheet = New-Object Drawing.Bitmap ($width + 16 + $right.Width), ([Math]::Max($height, $right.Height))
		$paint = [Drawing.Graphics]::FromImage($sheet)
		$paint.InterpolationMode = 'HighQualityBicubic'
		$paint.Clear([Drawing.Color]::FromArgb(128, 128, 128))
		$paint.DrawImage($left, 0, 0, $width, $height)
		$paint.DrawImage($right, $width + 16, 0, $right.Width, $right.Height)
		$paint.Dispose(); $left.Dispose(); $right.Dispose()
		$sheet.Save((Join-Path $last "compare_${theme}_$name.png"), [Drawing.Imaging.ImageFormat]::Png)
		$sheet.Dispose()
	}
}

# All the screens of a theme are divided between six clients: each of them
# mostly waits for a screen to come to rest, so the processor is not busy
$parts = if ($Scene -contains 'all') { 6 } else { 1 }
$queue = New-Object Collections.Queue
foreach ($size in $Scale) { foreach ($name in $Theme) { foreach ($part in 1..$parts) { $queue.Enqueue(@{ Theme = $name; Scale = $size; Part = $part }) } } }
$failed = $false
$runs = @(); $active = @()
while ($queue.Count -or $active) {
	while ($queue.Count -and $active.Count -lt $Jobs) {
		$next = $queue.Dequeue()
		$run = Start-Shots $next.Theme $next.Scale $next.Part $parts
		$runs += $run; $active += $run
	}
	Start-Sleep -Milliseconds 200
	$active = @($active | Where-Object {
		if ($_.Process.HasExited) { return $false }
		if (([DateTime]::Now - $_.Started).TotalSeconds -lt $Timeout + 60) { return $true }
		$_.Process.Kill()
		Write-Host "FAIL: $($_.Theme) $($_.Scale)% did not finish in time"
		$script:failed = $true
		return $false
	})
}
foreach ($group in $runs | Group-Object { "$($_.Theme)_$($_.Scale)" }) {
	$folder = Join-Path $last $group.Name
	$pictures = Join-Path $folder 'screenshots'
	New-Item -ItemType Directory -Force $pictures | Out-Null
	foreach ($run in $group.Group) {
		$name = "$($run.Theme) $($run.Scale)%"
		$log = Join-Path $run.Run 'test_log.txt'
		$lines = if (Test-Path $log) { @(Get-Content $log -Encoding UTF8) } else { @() }
		$lines | Where-Object { $_ -match 'TEST_RESULT: FAIL|UI_WARNING' } | Select-Object -Unique -First 60 |
			ForEach-Object { Write-Host "${name}: $_" }
		if ($lines -match 'TEST_RESULT: FAIL') { $failed = $true }
		if (-not ($lines -match 'TEST_COMPLETE')) {
			Write-Host "FAIL: $name stopped before the end, exit code $($run.Process.ExitCode), log: $log"
			$lines | Select-Object -Last 8 | ForEach-Object { Write-Host "  $_" }
			$failed = $true
		}
		Add-Content (Join-Path $folder 'test_log.txt') $lines -Encoding UTF8
		Get-ChildItem (Join-Path $run.Run 'screenshots') -File -ErrorAction SilentlyContinue | Move-Item -Destination $pictures
	}
	New-Sheet $pictures $group.Group[0].Theme (Join-Path $last "sheet_$($group.Name)")
	if ($group.Group[0].Scale -eq 100) { New-Compare $pictures $group.Group[0].Theme }
}
Write-Host ("{0} ({1:mm\:ss})" -f $(if ($failed) { 'FAIL: see above' } else { "OK: $last" }), $watch.Elapsed)
exit [int]$failed
