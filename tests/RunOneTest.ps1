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
Write-Host ("Starting {0} {1}: {2}" -f $Mode, $Action, $Exe)
$process = Start-Process -FilePath $Exe -ArgumentList $arguments -PassThru -NoNewWindow
if (-not $process.WaitForExit($TimeoutSeconds * 1000)) {
    Write-Error ("TIMEOUT: {0} {1} did not exit within {2}s (PID {3})" -f $Mode, $Action, $TimeoutSeconds, $process.Id)
    Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
    exit 124
}
$process.Refresh()
if ($process.ExitCode -ne 0) {
    Write-Error ("FAILED: {0} {1} returned exit code {2}" -f $Mode, $Action, $process.ExitCode)
    exit $process.ExitCode
}
Write-Host ("Completed {0} {1} successfully." -f $Mode, $Action)
exit 0
