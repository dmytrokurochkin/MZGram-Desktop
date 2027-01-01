# A folder with the last local build for a person to try: own data, own
# Downloads, no tg:// registration, no login in it.
#
#   test_folder.ps1 -Scenario steps.md         makes out\mzgram-test-<commit>
#   test_folder.ps1 -Scenario steps.md -Open   and starts it
#
# In the scenario {COMMIT}, {BRANCH} and {SHA256} are filled in. Folders made
# earlier may hold somebody's login: they are never reused nor deleted.
param(
	[Parameter(Mandatory)][string]$Scenario,
	[switch]$Open
)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$built = Join-Path $source 'out\dev\Debug'
$text = [IO.File]::ReadAllText((Resolve-Path $Scenario).Path)
$changed = @(git -C $source status --porcelain --untracked-files=no | Where-Object { $_ -notmatch 'Telegram/ThirdParty/' })
if ($changed) { Write-Host 'FAIL: commit first, the folder is named after the commit:'; $changed | ForEach-Object { Write-Host $_ }; exit 1 }
$commit = git -C $source rev-parse --short=10 HEAD
$target = Join-Path $source "out\mzgram-test-$commit"
if (Test-Path $target) { Write-Host "FAIL: $target already exists and may hold a login, it is left alone"; exit 1 }
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1')
if ($LASTEXITCODE) { exit $LASTEXITCODE }

foreach ($folder in 'app\TelegramForcePortable\tdata', 'profile', 'saved') { New-Item -ItemType Directory -Force (Join-Path $target $folder) | Out-Null }
Copy-Item "$built\MZGram.exe", "$built\Updater.exe" "$target\app"
Copy-Item -Recurse "$built\modules" "$target\app"
Set-Content "$target\app\TelegramForcePortable\tdata\experimental_options.json" '{"skip-url-scheme-register": true}' -Encoding Ascii
Set-Content "$target\start-test.cmd" -Encoding Ascii -Value @'
@echo off
rem Test MZGram: own data, own Downloads and AppData, no tg:// registration.
setlocal
set "ROOT=%~dp0"
set "USERPROFILE=%ROOT%profile"
set "APPDATA=%ROOT%profile\AppData\Roaming"
set "LOCALAPPDATA=%ROOT%profile\AppData\Local"
if not exist "%ROOT%app\TelegramForcePortable\tdata\experimental_options.json" (
  echo The test folder is not complete, MZGram was not started.
  pause
  exit /b 1
)
for %%F in (Desktop Documents Downloads Music Pictures Videos) do if not exist "%USERPROFILE%\%%F" mkdir "%USERPROFILE%\%%F"
start "" /D "%ROOT%app" "%ROOT%app\MZGram.exe"
'@
$text = $text.Replace('{COMMIT}', $commit).Replace('{BRANCH}', (git -C $source branch --show-current)).Replace('{SHA256}', (Get-FileHash "$target\app\MZGram.exe").Hash.ToLower())
[IO.File]::WriteAllText("$target\SCENARIO.md", $text)
Write-Host "OK: $target"
if ($Open) { & "$target\start-test.cmd" }
exit 0
