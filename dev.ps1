[CmdletBinding()]
param(
    [ValidateSet('debug', 'release')]
    [string]$Config = 'debug',
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$AppArgs
)

& (Join-Path $PSScriptRoot 'tools/dev.ps1') -Config $Config @AppArgs
exit $LASTEXITCODE
