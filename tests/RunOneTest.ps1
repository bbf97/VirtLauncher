param(
    [Parameter(Mandatory=$true)][string]$Exe,
    [Parameter(Mandatory=$true)][string]$Dll,
    [Parameter(Mandatory=$true)][string]$Hive,
    [Parameter(Mandatory=$true)][ValidateSet("appkey","mount","auto")][string]$Mode,
    [Parameter(Mandatory=$true)][ValidateSet("write","verify")][string]$Action,
    [Parameter(Mandatory=$true)][string]$TestId,
    [int]$TimeoutSeconds = 30
)

$arguments = '"' + $Dll + '" "' + $Hive + '" ' + $Mode + ' ' + $Action + ' ' + $TestId
$tracePath = $Hive + ".trace"
$env:VIRTHOOK_HIVE_TRACE = $tracePath
Remove-Item -LiteralPath $tracePath -Force -ErrorAction SilentlyContinue
Write-Host ("Starting {0} {1}: {2}" -f $Mode, $Action, $Exe)

$startInfo = New-Object System.Diagnostics.ProcessStartInfo
$startInfo.FileName = $Exe
$startInfo.Arguments = $arguments
$startInfo.UseShellExecute = $false
$startInfo.CreateNoWindow = $false

$process = New-Object System.Diagnostics.Process
$process.StartInfo = $startInfo
if (-not $process.Start()) {
    Write-Error ("Unable to start {0}" -f $Exe)
    exit 126
}

if (-not $process.WaitForExit($TimeoutSeconds * 1000)) {
    Write-Error ("TIMEOUT: {0} {1} did not exit within {2}s (PID {3})" -f $Mode, $Action, $TimeoutSeconds, $process.Id)
    try { $process.Kill() } catch {}
    if (Test-Path -LiteralPath $tracePath) {
        Write-Host "Hive trace before timeout:"
        Get-Content -LiteralPath $tracePath | ForEach-Object { Write-Host $_ }
    }
    exit 124
}

$process.Refresh()
$exitCode = $process.ExitCode
Write-Host ("Process exited with code {0}" -f $exitCode)
if ($exitCode -ne 0) {
    if (Test-Path -LiteralPath $tracePath) {
        Write-Host "Hive trace for failed process:"
        Get-Content -LiteralPath $tracePath | ForEach-Object { Write-Host $_ }
    }
    Write-Error ("FAILED: {0} {1} returned exit code {2}" -f $Mode, $Action, $exitCode)
    exit $exitCode
}

Write-Host ("Completed {0} {1} successfully." -f $Mode, $Action)
exit 0
