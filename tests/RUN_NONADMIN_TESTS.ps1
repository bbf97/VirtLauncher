$ErrorActionPreference = "Stop"

$userName = "VirtHookNonAdminTest"
$passwordText = "VhTest_" + [Guid]::NewGuid().ToString("N") + "_2026!"
$securePassword = ConvertTo-SecureString $passwordText -AsPlainText -Force

try {
    $existing = Get-LocalUser -Name $userName -ErrorAction SilentlyContinue
    if ($existing) {
        Remove-LocalUser -Name $userName
    }

    New-LocalUser -Name $userName -Password $securePassword -PasswordNeverExpires -UserMayNotChangePassword | Out-Null
        $userGroupMembers = Get-LocalGroupMember -Group "Users"
    $memberName = "$env:COMPUTERNAME\$userName"
    if (-not ($userGroupMembers | Where-Object { $_.Name -ieq $memberName })) {
        Add-LocalGroupMember -Group "Users" -Member $userName
    }

    # The test account only needs to read the checked-out binaries and scripts.
    & icacls $env:GITHUB_WORKSPACE /grant "*S-1-5-32-545:(OI)(CI)RX" /T /C | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "Unable to grant read/execute access to the test workspace."
    }

    $startInfo = New-Object System.Diagnostics.ProcessStartInfo
    $startInfo.FileName = Join-Path $env:WINDIR "System32\cmd.exe"
    $startInfo.Arguments = '/c "' + (Join-Path $env:GITHUB_WORKSPACE "tests\RUN_TESTS.bat") + '"'
    $startInfo.WorkingDirectory = $env:GITHUB_WORKSPACE
    $startInfo.UserName = $userName
    $startInfo.Domain = "."
    $startInfo.Password = $securePassword
    $startInfo.LoadUserProfile = $true
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true

    $process = New-Object System.Diagnostics.Process
    $process.StartInfo = $startInfo
    if (-not $process.Start()) {
        throw "Unable to start non-administrator regression process."
    }

    $stdoutTask = $process.StandardOutput.ReadToEndAsync()
    $stderrTask = $process.StandardError.ReadToEndAsync()
    if (-not $process.WaitForExit(180000)) {
        try { $process.Kill() } catch {}
        throw "Non-administrator APPKEY regression exceeded 180 seconds."
    }
    $process.WaitForExit()
    Write-Host $stdoutTask.Result
    if ($stderrTask.Result) { Write-Host $stderrTask.Result }

    if ($process.ExitCode -ne 0) {
        throw "Non-administrator APPKEY regression failed with exit code $($process.ExitCode)."
    }

    Write-Host "NON-ADMIN APPKEY TESTS PASSED."
}
finally {
    Remove-LocalUser -Name $userName -ErrorAction SilentlyContinue
}
