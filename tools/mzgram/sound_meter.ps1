# Does a running test client really give sound to the sound card? Reads the
# level Windows shows for that program, records nothing.
#
#   sound_meter.ps1 -PathPart out\dev\e2e_live -Out levels.txt
#
# PathPart is a part of its command line: the client in daily use is skipped.
# The last line of the output is OK or FAIL with the numbers.
param(
	[Parameter(Mandatory)][string]$PathPart,
	[Parameter(Mandatory)][string]$Out,
	[int]$Seconds = 240
)

$ErrorActionPreference = 'Stop'
Add-Type @"
using System; using System.Runtime.InteropServices;
[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] class Enumr {}
[Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IEnumr { int a(); [PreserveSig] int GetDefaultAudioEndpoint(int f, int r, out IDev d); }
[Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IDev { [PreserveSig] int Activate(ref Guid id, int ctx, IntPtr p, [MarshalAs(UnmanagedType.IUnknown)] out object o); }
[Guid("77AA99A0-1BD6-484F-8BC7-2C654C9A9B6F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IMgr { int a(); int b(); [PreserveSig] int GetSessionEnumerator(out ISess s); }
[Guid("E2F5BB11-0570-40CA-ACDD-3AA01277DEE8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface ISess { [PreserveSig] int GetCount(out int n); [PreserveSig] int GetSession(int i, [MarshalAs(UnmanagedType.IUnknown)] out object s); }
[Guid("bfb7ff88-7239-4fc9-8fa2-07c950be9c6d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface ICtl { int a(); int b(); int c(); int d(); int e(); int f(); int g(); int h(); int i(); int j(); int k(); [PreserveSig] int GetProcessId(out uint p); }
[Guid("C02216F6-8C67-4B5B-9D00-D008E73E0064"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IMeter { [PreserveSig] int GetPeakValue(out float v); }
public static class Meter {
  public static float Read(uint pid) {
    IDev d; ((IEnumr)new Enumr()).GetDefaultAudioEndpoint(0, 1, out d);
    var id = typeof(IMgr).GUID; object o; d.Activate(ref id, 23, IntPtr.Zero, out o);
    ISess s; ((IMgr)o).GetSessionEnumerator(out s); int n; s.GetCount(out n); float best = -1;
    for (int i = 0; i < n; i++) { object c; s.GetSession(i, out c); uint p; ((ICtl)c).GetProcessId(out p);
      if (p == pid) { float v; ((IMeter)c).GetPeakValue(out v); if (v > best) best = v; } }
    return best; } }
"@

$watch = [Diagnostics.Stopwatch]::StartNew()
$levels = New-Object Collections.Generic.List[double]
$rows = New-Object Collections.Generic.List[string]
$process = $null; $gap = 0.0; $silentFrom = -1.0
while ($watch.Elapsed.TotalSeconds -lt $Seconds) {
	if (-not $process) {
		$found = Get-CimInstance Win32_Process -Filter "Name='MZGram.exe'" |
			Where-Object { $_.CommandLine -and $_.CommandLine.Contains($PathPart) } | Select-Object -First 1
		if ($found) { $process = Get-Process -Id $found.ProcessId -ErrorAction SilentlyContinue }
	} elseif ($process.HasExited) { break }
	if ($process) {
		$now = $watch.Elapsed.TotalSeconds
		$level = [double][Meter]::Read([uint32]$process.Id)
		$rows.Add([string]::Format([Globalization.CultureInfo]::InvariantCulture, '{0:0.0} {1:0.0000}', $now, $level))
		# Below zero: the program has not opened the sound card yet
		if ($level -ge 0) {
			$levels.Add($level)
			if ($level -gt 0.003) {
				if ($silentFrom -ge 0) { $gap = [Math]::Max($gap, $now - $silentFrom) }
				$silentFrom = -1.0
			} elseif ($silentFrom -lt 0) { $silentFrom = $now }
		}
	}
	Start-Sleep -Milliseconds 100
}
Set-Content $Out $rows -Encoding Ascii
$loud = @($levels | Where-Object { $_ -gt 0.003 }).Count
$good = $levels.Count -gt 0 -and $loud / $levels.Count -gt 0.5
$text = [string]::Format([Globalization.CultureInfo]::InvariantCulture,
	'{0}: sound in {1} of {2} samples, longest silence between sounds {3:0.0} s', $(if ($good) { 'OK' } else { 'FAIL' }), $loud, $levels.Count, $gap)
Add-Content $Out $text -Encoding Ascii
Write-Host $text
exit [int](-not $good)
