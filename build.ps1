[CmdletBinding()]
param(
    [ValidateSet('debug', 'release')]
    [string]$Config = 'debug',
    [switch]$Clean,
    [switch]$Run,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$RunArgs
)

& (Join-Path $PSScriptRoot 'tools/build.ps1') -Config $Config -Clean:$Clean -Run:$Run @RunArgs
exit $LASTEXITCODE
