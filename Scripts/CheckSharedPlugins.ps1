# Read-only. Check source roots before building, or verify DLLs and editor logs after a build.
[CmdletBinding()]
param(
    [string[]]$ProjectRoot = @(),
    [string]$EngineRoot,
    [switch]$CheckBuild,
    [string[]]$EditorLog,
    [ValidatePattern('^[A-Za-z0-9_]+$')] [string[]]$DefaultEnabledExtras=@(),
    [ValidatePattern('^[A-Za-z0-9_]+$')] [string[]]$AdditionalPlugins=@()
)
$ErrorActionPreference='Stop'
if (!$EngineRoot) {
    $EngineRoot = if ($env:DCS_ENGINE_ROOT) { $env:DCS_ENGINE_ROOT } else {
        [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../../../..'))
    }
}
if (!$ProjectRoot.Count -and (Get-Command git -ErrorAction SilentlyContinue)) {
    $ProjectRoot=@(git -C "$PSScriptRoot/.." config --local --get-all dcs.host 2>$null)
}
if (!$ProjectRoot.Count -and $env:DCS_DEMO_ROOT) {$ProjectRoot=@($env:DCS_DEMO_ROOT)}
$engine=Join-Path $EngineRoot 'Engine'
$market=Join-Path $engine 'Plugins\Marketplace'
$names=@('DreamComputeShader','Compushady') + $AdditionalPlugins
$problems=[Collections.Generic.List[string]]::new()
function Get-SharedPluginDirectory([string]$PluginName) {
    # UnrealBridge is checked out with its upstream Python client and tools.
    if ($PluginName -eq 'UnrealBridge') { return (Join-Path $market 'UnrealBridge\Plugin\UnrealBridge') }
    return (Join-Path $market $PluginName)
}
function Test-PluginTree([string]$Base,[bool]$AtEngine) {
    if(!(Test-Path -LiteralPath $Base -PathType Container)){return}
    $todo=[Collections.Generic.Stack[string]]::new()
    $todo.Push([IO.Path]::GetFullPath($Base))
    $visited=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    while($todo.Count){
        $dir=$todo.Pop()
        $item=Get-Item -LiteralPath $dir -Force
        $real=$dir
        if($item.LinkType){
            $real=$item.ResolveLinkTarget($true).FullName
            if(!$real -or !(Test-Path -LiteralPath $real)){continue}
        }
        if(!$visited.Add($real)){continue}
        $files=@([IO.Directory]::EnumerateFiles($dir,'*.uplugin'))
        foreach($file in $files){
            $id=[IO.Path]::GetFileNameWithoutExtension($file)
            if($id -notin $names){continue}
            $expected=Join-Path (Get-SharedPluginDirectory $id) "$id.uplugin"
            if(!$AtEngine -or $file -ne $expected){$problems.Add("Duplicate plugin $file (directory target $real)")}
        }
        if($files.Count){continue}
        foreach($path in [IO.Directory]::EnumerateDirectories($dir)){
            if([IO.Path]::GetFileName($path) -notin @('.git','Intermediate','Binaries','DerivedDataCache','Saved','node_modules')){$todo.Push($path)}
        }
    }
}
if($CheckBuild){$buildId=(Get-Content -Raw -LiteralPath "$engine\Binaries\Win64\UnrealEditor.modules"|ConvertFrom-Json).BuildId}
foreach($name in $names){
    $dir=Get-SharedPluginDirectory $name
    $plugin=Get-Item -LiteralPath "$dir\$name.uplugin"
    $descriptor=Get-Content -LiteralPath $plugin.FullName -Raw|ConvertFrom-Json
    $defaultOn=$name -in $AdditionalPlugins -and $name -in $DefaultEnabledExtras -and $name -notin 'DreamComputeShader','Compushady'
    # FPlugin::IsEnabledByDefault resolves an omitted flag to false for engine plugins.
    # Keep the explicit declaration requirement for the two base installation checks.
    $enabled = $descriptor.EnabledByDefault
    if ($null -eq $enabled -and $name -in $AdditionalPlugins -and $name -notin 'DreamComputeShader','Compushady') { $enabled = $false }
    if($plugin.LinkType -or $plugin.Directory.LinkType -or $enabled -ne $defaultOn){$problems.Add("Check location and default enablement of $name")}
    if($name -eq 'DreamComputeShader'){
        foreach($module in 'DreamComputeShader','DreamComputeShaderEditor','DreamComputeShaderExamples'){
            if($module -notin $descriptor.Modules.Name){$problems.Add("Missing $module in $name")}
        }
    }
    if($CheckBuild){
        $manifest=Get-Content -LiteralPath "$dir\Binaries\Win64\UnrealEditor.modules" -Raw|ConvertFrom-Json
        if(!$buildId -or $manifest.BuildId -ne $buildId){$problems.Add("Wrong BuildId in $dir")}
        foreach($module in $descriptor.Modules.Name){
            $dll=$manifest.Modules.$module
            if(!$dll -or !(Test-Path -LiteralPath "$dir\Binaries\Win64\$dll" -PathType Leaf)){$problems.Add("Missing DLL for $module")}
        }
    }
    Write-Output "$name $($descriptor.VersionName) $dir"
}
Test-PluginTree "$engine\Plugins" $true
foreach($project in $ProjectRoot){
    if(!(Test-Path -LiteralPath $project)){Write-Warning "Absent project $project";continue}
    Test-PluginTree (Join-Path $project 'Plugins') $false
    foreach($file in Get-ChildItem -LiteralPath $project -File -Filter '*.uproject'){
        $data=Get-Content -Raw -LiteralPath $file.FullName |ConvertFrom-Json
        foreach($extra in $data.AdditionalPluginDirectories){
            $external=[IO.Path]::GetFullPath($extra,$file.DirectoryName)
            if($external -ne $market){Test-PluginTree $external $false}
        }
    }
}
foreach($log in $EditorLog){
    $lines=Get-Content -LiteralPath $log
    foreach($name in $names){
        $dir=Get-SharedPluginDirectory $name
        $modules=(Get-Content -Raw -LiteralPath "$dir\$name.uplugin" | ConvertFrom-Json).Modules.Name
        $module=if($name -in $modules){$name}else{@($modules)[0]}
        $expected=(Join-Path $dir "Binaries\Win64\UnrealEditor-$module.dll").Replace('\','/')
        $matchesForModule=@($lines|Where-Object {$_ -like "*InternalLoadLibrary: '$module' (*"})
        if(!$matchesForModule.Count -or ($matchesForModule|Where-Object {!$_.Replace('\','/').Contains($expected)})){$problems.Add("Expected $expected in $log")}
    }
}
if($problems.Count){throw ($problems -join [Environment]::NewLine)}
Write-Output "Shared DCS check passed ($($ProjectRoot.Count) project roots requested)."
