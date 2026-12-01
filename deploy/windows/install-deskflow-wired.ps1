# SPDX-License-Identifier: MIT
# Run as an administrator with the Deskflow Wired MSI built from this repository.
param(
    [Parameter(Mandatory)]
    [string]$Installer
)

$ErrorActionPreference = 'Stop'
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this installer from an elevated PowerShell window.'
}
$path = (Resolve-Path -LiteralPath $Installer).Path
if ([IO.Path]::GetExtension($path) -ne '.msi') {
    throw 'The installer argument must be a Deskflow Wired MSI file.'
}
$capability = 'OpenSSH.Client~~~~0.0.1.0'
if ((Get-WindowsCapability -Online -Name $capability).State -ne 'Installed') {
    Add-WindowsCapability -Online -Name $capability | Out-Null
}
if (-not (Test-Path -LiteralPath "$env:WINDIR\System32\OpenSSH\ssh.exe")) {
    throw 'The Windows OpenSSH client is not yet available.'
}
$process = Start-Process -FilePath "$env:WINDIR\System32\msiexec.exe" -ArgumentList @('/i', ('"' + $path + '"')) -Wait -PassThru
exit $process.ExitCode
