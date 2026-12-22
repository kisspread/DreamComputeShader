# Compatibility entry point. New scripts should call .skill/dcs.ps1 directly.
& "$PSScriptRoot/../.skill/dcs.ps1" @args
exit $LASTEXITCODE
