# Requires the Qt msvc-debug build (VisionStation + ManualDialogTest) and TrayTransfer.exe.
# Each run uses a new world, separate images and non-default loopback ports.
param([ValidateRange(1025,63000)][int]$Port=15190,[switch]$CylinderTimeout,[switch]$FiniteLoad,
  [switch]$SortSix,[switch]$ResetOnly,[ValidateSet('timeout','error')][string]$VisionFault,[string]$ControllerExe)
if ([int][bool]$CylinderTimeout+[int][bool]$FiniteLoad+[int][bool]$SortSix+[int][bool]$ResetOnly+[int][bool]$VisionFault -gt 1) {
  throw "Run the station cases separately."
}
$ErrorActionPreference='Stop'
$controller=(Resolve-Path -LiteralPath "$PSScriptRoot/..").Path
$project=(Resolve-Path -LiteralPath "$controller/../..").Path
$lab=(Resolve-Path -LiteralPath "$project/../..").Path
$webots=if ($env:WEBOTS_HOME) { (Resolve-Path -LiteralPath $env:WEBOTS_HOME).Path } else { Join-Path $lab 'Webots' }
$bin=Join-Path $webots 'msys64/ucrt64/bin'
$build=Join-Path $lab 'apps/VisionStation/build'
$qt=Join-Path $build 'msvc-debug'
$root=Join-Path $build ("station-check-"+[guid]::NewGuid().ToString("N"))
$oldPath=$env:Path
$oldPort=$env:VISION_PLC_PORT
$oldCapture=$env:VISION_CAPTURE_ROOT

function Assert-StationPortFree([int]$Number) {
    if ($Number -eq 1502) { throw 'Do not run tests on port 1502' }
    $listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,$Number)
    try { $listener.Start() } finally { $listener.Stop() }
}
function Invoke-StationCheckApp([string]$Name,[string[]]$Options) {
    $params=@{FilePath="$qt/$Name.exe"; WorkingDirectory=$qt; WindowStyle='Hidden'
        RedirectStandardOutput="$root/$Name.log"; RedirectStandardError="$root/$Name.err"
        PassThru=$true; Wait=$true}
    if ($Options) { $params.ArgumentList=$Options }
    $app=Start-Process @params
    if ($app.ExitCode -ne 0) { throw "$Name failed $($app.ExitCode). Inspect $root" }
    Write-Output "$Name PASS"
}

Assert-StationPortFree $Port
Assert-StationPortFree ($Port+2000)
New-Item -ItemType Directory -Path "$root/worlds","$root/controllers/TrayTransfer","$root/controllers/TestGuard","$root/captures" | Out-Null
Write-Output "Isolated world: $root"
try {
    $env:VISION_PLC_PORT=[string]$Port
    $env:VISION_CAPTURE_ROOT="$root/captures"
    $env:Path="$bin/cpp;$bin;$webots/msys64/usr/bin;$oldPath"
    & "$bin/g++.exe" -std=c++17 -Wall -Wextra "-I$controller" "$PSScriptRoot/InterlockTest.cpp" "$controller/interlock/InterlockManager.cpp" "$controller/process/sequences/TrayInspection.cpp" -o "$root/InterlockTest.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Cannot compile InterlockTest' }
    & "$root/InterlockTest.exe"
    if ($LASTEXITCODE -ne 0) { throw 'InterlockTest failed' }
    & "$bin/gcc.exe" "-I$webots/include/controller/c" "$PSScriptRoot/TestGuard.c" "$webots/lib/controller/Controller.dll" -o "$root/controllers/TestGuard/TestGuard.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Cannot compile TestGuard' }
    $env:Path=$oldPath
    Copy-Item -LiteralPath "$project/meshes" -Destination "$root/meshes" -Recurse
    if (!$ControllerExe) { $ControllerExe="$controller/TrayTransfer.exe" }
    Copy-Item -LiteralPath $ControllerExe -Destination "$root/controllers/TrayTransfer/TrayTransfer.exe"
    $world=Get-Content -LiteralPath "$project/worlds/tray_pockets.wbt" -Raw -Encoding UTF8
    if ($CylinderTimeout) {
        $pattern=[regex]'maxPosition 0\.020'
        if (!$pattern.IsMatch($world)) {throw 'No matching cylinder stroke'}
        $world=$pattern.Replace($world,'maxPosition 0.010',1)
    }
    $world+=[Environment]::NewLine+'Robot { name "guard" supervisor TRUE controller "TestGuard" }'
    [IO.File]::WriteAllText("$root/worlds/check.wbt",$world,[Text.UTF8Encoding]::new($false))
    # 仅调整独立测试窗口的相机浮层，确保验收截图能看到暂存台。
    $view="Webots Project File version R2027a`nrenderingDevicePerspectives: CameraStation:camera;1;0.25;0;0`n"
    [IO.File]::WriteAllText("$root/worlds/.check.wbproj",$view,[Text.UTF8Encoding]::new($false))
    $sim=Start-Process -WindowStyle Hidden -FilePath "$bin/webots.exe" -WorkingDirectory $root -PassThru -RedirectStandardOutput "$root/out.log" -RedirectStandardError "$root/err.log" -ArgumentList @('--batch','--mode=fast','--minimize','--stdout','--stderr',("--port="+($Port+2000)),('"'+$root+'/worlds/check.wbt"'))
    $ready=$false
    for ($i=0;$i -lt 60;$i++) {
        Start-Sleep -Milliseconds 500
        $probe=[Net.Sockets.TcpClient]::new()
        try { $probe.Connect('127.0.0.1',$Port); $ready=$true; break } catch {} finally { $probe.Dispose() }
    }
    if (!$ready) { throw "Webots failed to start. Inspect $root/err.log" }
    $testOptions=@('--port',$Port,'--root',$env:VISION_CAPTURE_ROOT)
    if ($CylinderTimeout) {
        $testOptions+='--cylinder-timeout'
    } elseif ($ResetOnly) {
        $testOptions+='--reset-only'
    } elseif ($SortSix) {
        Invoke-StationCheckApp 'VisionStation' @('--plc-test','--six')
        $testOptions+='--sorted'
    } elseif ($VisionFault) {
        $testOptions+=@('--vision-fault',$VisionFault)
    } elseif ($FiniteLoad) {
        $testOptions+='--finite-load'
    } else {
        Invoke-StationCheckApp 'ManualDialogTest'
        Invoke-StationCheckApp 'VisionStation' @('--plc-test')
    }
    & python "$PSScriptRoot/station_integration.py" @testOptions
    if ($LASTEXITCODE -ne 0) { throw 'Webots integration failed' }
} finally {
    $env:Path=$oldPath
    $env:VISION_PLC_PORT=$oldPort
    $env:VISION_CAPTURE_ROOT=$oldCapture
    New-Item -ItemType File -Path "$root/done" -Force | Out-Null
    if ($sim) { $null=$sim.WaitForExit(10000) }
}
