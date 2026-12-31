# Local Debug build of MZGram Desktop for Windows x64.
#
#   build.ps1                     build MZGram.exe (only what changed)
#   build.ps1 -Check a.cpp,b.cpp  only compile these files, no linking
#   build.ps1 -Tests              build and run mzgram_tests
#   build.ps1 -Setup file.tar.zst unpack the libraries (once)
#
# The first build compiles everything, the next ones only what changed.
# Libraries come from the "MZGram dev libraries" workflow. The result is
# out\dev\Debug\MZGram.exe: start it with shots.ps1, never directly.
param(
	[string[]]$Check = @(),
	[switch]$Tests,
	[string]$Setup = '',
	[int]$Jobs = 8
)

$ErrorActionPreference = 'Stop'
# "powershell -File" hands over a list as one string
$Check = @($Check -split ',' | Where-Object { $_ })
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$parent = Split-Path $source
$out = Join-Path $source 'out\dev'
$log = Join-Path $out 'build.log'
$watch = [Diagnostics.Stopwatch]::StartNew()

function Finish([int]$code, [string]$text) {
	Write-Host ("{0} ({1:mm\:ss})" -f $text, $watch.Elapsed)
	exit $code
}

if ($Setup) {
	foreach ($name in 'Libraries', 'ThirdParty') {
		if (Test-Path (Join-Path $parent $name)) { Finish 1 "FAIL: $parent\$name already exists, move it away first" }
	}
	# Symbolic links need a right a normal user has not: the ones in the
	# archive are not made. The build needs only the Rust ones, they are all
	# rustup.exe under another name.
	$ErrorActionPreference = 'Continue'
	cmd /c "`"$env:SystemRoot\System32\tar.exe`" -xf `"$Setup`" -C `"$parent`" 2>nul"
	$ErrorActionPreference = 'Stop'
	$rust = Join-Path $parent 'ThirdParty\rust\cargo\bin'
	if (-not (Test-Path "$rust\rustup.exe") -or -not (Test-Path (Join-Path $parent 'Libraries\mzgram-dev-libs.txt'))) {
		Finish 1 'FAIL: could not unpack the libraries'
	}
	foreach ($name in 'cargo', 'rustc', 'rustdoc') {
		if (-not (Test-Path "$rust\$name.exe")) { Copy-Item "$rust\rustup.exe" "$rust\$name.exe" }
	}
	Finish 0 'OK: libraries unpacked'
}
if (-not (Test-Path (Join-Path $parent 'Libraries\win64'))) {
	Finish 1 "FAIL: no $parent\Libraries\win64. Run the 'MZGram dev libraries' workflow, download its artifact, then build.ps1 -Setup <file>"
}
New-Item -ItemType Directory -Force $out | Out-Null

# One build at a time in this folder: the second one waits
$mutex = New-Object Threading.Mutex($false, 'Local\MZGramDevBuild')
try { $free = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $free = $true }
if (-not $free) {
	Write-Host 'Another build is running, waiting for it.'
	try { [void]$mutex.WaitOne() } catch [Threading.AbandonedMutexException] { }
}

# The same compiler as in mzgram-windows.yml
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { Finish 1 'FAIL: Visual Studio Build Tools not found' }
if (-not $env:MZGRAM_DEV_ENV) {
	cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" 10.0.26100.0 -vcvars_ver=14.44 >nul 2>&1 && set" | ForEach-Object {
		if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
	}
	$tools = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"
	$env:PATH = "$tools\CMake\bin;$tools\Ninja;$env:PATH"
	$env:MZGRAM_DEV_ENV = '1'
}
if (-not (Get-Command cl -ErrorAction SilentlyContinue)) { Finish 1 'FAIL: the 14.44 C++ toolset is not installed' }

# Typing and the messenger in use stay responsive while it compiles
[Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'BelowNormal'

function Invoke-Logged([string]$command) {
	$ErrorActionPreference = 'Continue'
	cmd /c "$command >> `"$log`" 2>&1"
	return $LASTEXITCODE
}

function Show-Errors {
	$lines = @(Select-String -Path $log -Pattern '\berror\b\s*(:|[A-Z]+\d+)|CMake Error|^FAIL|ninja: error|fatal error|panicked at' | ForEach-Object { $_.Line.Trim() } | Select-Object -Unique -First 40)
	if ($lines) { $lines | ForEach-Object { Write-Host $_ } } else { Get-Content $log -Tail 30 }
	Write-Host "Full log: $log"
}

# Added after the options of the project: linking only what changed takes
# seconds instead of more than a minute (and 6 GB more in out\dev)
$env:_LINK_ = '/DEBUG:FULL /INCREMENTAL'

# ninja configures again by itself when a CMake file changes
$env:PYTHONPATH = Join-Path $PSScriptRoot 'python'

Set-Content $log '' -Encoding utf8
if (-not (Test-Path (Join-Path $out 'build.ninja'))) {
	Write-Host 'Configuring.'
	$env:QT = (Select-String -Path "$source\Telegram\build\qt_version.py" -Pattern "\['QT'\] = '([\d.]+)'").Matches[0].Groups[1].Value
	# ThirdParty\python came from the build server and does not start here
	$python = foreach ($path in @(Get-Command python -All -ErrorAction SilentlyContinue | ForEach-Object Source) +
		@(Get-ChildItem "$env:ProgramFiles\Python3*\python.exe", "$env:LOCALAPPDATA\Programs\Python\Python3*\python.exe" -ErrorAction SilentlyContinue | ForEach-Object FullName)) {
		if ($path -notlike '*\WindowsApps\*' -and $path -notlike "$parent\*") { $path; break }
	}
	if (-not $python) { Finish 1 'FAIL: install Python 3 first' }
	# The public test API: this build shows made-up data and never signs in
	$code = Invoke-Logged ("cmake -S `"$source`" -B `"$out`" -G `"Ninja Multi-Config`"" +
		' -D CMAKE_CONFIGURATION_TYPES=Debug -D CMAKE_MSVC_DEBUG_INFORMATION_FORMAT=' +
		" -D Python3_EXECUTABLE=`"$($python.Replace('\', '/'))`"" +
		' -D TDESKTOP_API_TEST=ON -D DESKTOP_APP_DISABLE_AUTOUPDATE=OFF' +
		' -D DESKTOP_APP_DISABLE_CRASH_REPORTS=ON -D DESKTOP_APP_TEST_APPS=ON')
	if ($code) {
		# A half-made tree would skip the configuring next time
		Remove-Item (Join-Path $out 'build.ninja') -ErrorAction SilentlyContinue
		Show-Errors
		Finish 1 'FAIL: configuring'
	}
}

if ($Check) {
	$targets = foreach ($file in $Check) {
		$full = if (Test-Path $file) { (Resolve-Path $file).Path } else { (Resolve-Path (Join-Path $source $file)).Path }
		'"' + $full.Replace('\', '/') + '^"'
	}
	$code = Invoke-Logged "ninja -C `"$out`" -f build-Debug.ninja -k 0 -j $Jobs $targets"
	if ($code) { Show-Errors; Finish 1 'FAIL: does not compile' }
	Finish 0 "OK: compiled $($Check.Count) file(s)"
}

$target = if ($Tests) { 'mzgram_tests' } else { 'Telegram' }
$code = Invoke-Logged "ninja -C `"$out`" -f build-Debug.ninja -k 0 -j $Jobs $target"
if ($code) { Show-Errors; Finish 1 "FAIL: $target" }
if ($Tests) {
	$result = & "$out\Debug\mzgram_tests.exe"
	$code = $LASTEXITCODE
	$result | Where-Object { $_ -notmatch '^PASS' } | ForEach-Object { Write-Host $_ }
	if ($code) { Finish 1 'FAIL: mzgram_tests' }
	Finish 0 'OK: mzgram_tests'
}
Finish 0 "OK: $out\Debug\MZGram.exe"
