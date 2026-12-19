# Run as Administrator to stop and remove the TaskViewLiveMoveHelper scheduled task.
$ErrorActionPreference = 'Stop'

$isAdmin = ([Security.Principal.WindowsPrincipal] [Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator
)
if (-not $isAdmin) {
    Write-Error "Run this script from an elevated (Administrator) PowerShell window."
    exit 1
}

$taskName = 'TaskViewLiveMoveHelper'
if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
    Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
    Write-Host "Removed scheduled task '$taskName'."
}
Get-Process -Name 'taskview-move-helper' -ErrorAction SilentlyContinue | Stop-Process -Force
Write-Host "Done."
