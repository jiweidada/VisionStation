#requires -Version 7.2
# 只在本地隔离 MySQL 上注入故障。每个用例使用全新的账号和库，失败后保留现场。
[CmdletBinding()]
param(
    [string]$BuildDir='build/msvc-debug',
    [ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$TestInstance='mysql-stability',
    [switch]$IncludeScale,
    [switch]$KeepRunning
)
$ErrorActionPreference='Stop'
$project=Split-Path -Parent $PSScriptRoot
$setup=Join-Path $PSScriptRoot 'Setup-MySql.ps1'
if (![IO.Path]::IsPathRooted($BuildDir)) { $BuildDir=Join-Path $project $BuildDir }
foreach ($exe in 'RecoveryTest','StationDatabaseTest','ManagementTest') {
    if (!(Test-Path -LiteralPath "$BuildDir/$exe.exe")) { throw "请先编译 $BuildDir/$exe.exe" }
}
$token=[Guid]::NewGuid().ToString('N').Substring(0,8)
$logs=Join-Path $project "build/$TestInstance/run-$token"
New-Item -ItemType Directory -Path $logs | Out-Null
$pico=Join-Path $project 'tests/samples/electronics/pico/tray_001'
$chip=Join-Path $project 'tests/samples/electronics/lqfp48'
$round=Join-Path $project 'tests/samples/tray_missing_parts'
$previous=@{}
foreach ($key in 'VISION_MYSQL_TEST_CONFIG','QT_PLUGIN_PATH','QT_FORCE_STDERR_LOGGING','OPENCV_LOG_LEVEL') {
    $previous[$key]=[Environment]::GetEnvironmentVariable($key)
}
$started=$false
$probe=[Net.Sockets.TcpClient]::new()
try { $probe.Connect('127.0.0.1',15367); $existing=$true } catch { $existing=$false } finally { $probe.Dispose() }
try {
    $env:QT_PLUGIN_PATH=$null
    $env:QT_FORCE_STDERR_LOGGING='1'
    $env:OPENCV_LOG_LEVEL='ERROR'
    $index=0
    foreach ($case in 'normal','echo','carrier','measurements','placements','offline','management') {
        ++$index
        $file=Join-Path $logs "$case.mysql.ini"
        $installer=@{ TestInstance=$TestInstance; Name="visionstation_test_$($token)_$index"; Config=$file }
        if ($case -in 'measurements','placements') { $installer.InjectFailure=$case }
        & $setup @installer
        $started=$true
        $env:VISION_MYSQL_TEST_CONFIG=$file
        if ($case -eq 'offline') {
            $exe='StationDatabaseTest'
            $arguments=@($round,'--mysql')
        } elseif ($case -eq 'management') {
            $exe='ManagementTest'
            $arguments=@($chip,"$round/tray_001.png",$logs,'--mysql')
        } else {
            $exe='RecoveryTest'
            $arguments=@($pico,'--mysql',$case)
        }
        # Qt 的 Windows 调试流使用系统 ANSI 代码页，日志文件统一保存为 UTF-8。
        $consoleEncoding=[Console]::OutputEncoding
        try {
            [Console]::OutputEncoding=[Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.ANSICodePage)
            & "$BuildDir/$exe.exe" @arguments 2>&1 | ForEach-Object { "$_" } | Tee-Object -FilePath "$logs/$case.log"
        } finally {
            [Console]::OutputEncoding=$consoleEncoding
        }
        if ($LASTEXITCODE) { throw "用例 $case 失败，请查看 $logs/$case.log" }
    }
    Write-Host "PASS $index/7 MySQL tests. Logs: $logs"
    if ($IncludeScale) {
        $file=Join-Path $logs 'scale.mysql.ini'
        & $setup -TestInstance $TestInstance -Name "visionstation_test_$($token)_8" -Config $file
        $env:VISION_MYSQL_TEST_CONFIG=$file
        & "$BuildDir/HistoryTest.exe" --benchmark --seed 2>&1 | ForEach-Object { "$_" } | Tee-Object -FilePath "$logs/scale.log"
        if ($LASTEXITCODE) { throw "历史查询性能测试失败，请查看 $logs/scale.log" }
    }
} finally {
    foreach ($entry in $previous.GetEnumerator()) {
        [Environment]::SetEnvironmentVariable($entry.Key,$entry.Value,'Process')
    }
    if ($started -and !$existing -and !$KeepRunning) {
        # 断开连接后，服务端有时仍在回滚。保留原始测试失败信息，避免被清理错误覆盖。
        try { & $setup -TestInstance $TestInstance -Stop }
        catch { Write-Warning "测试实例仍在运行，确认空闲后用 -TestInstance $TestInstance -Stop 关闭。$($_.Exception.Message)" }
    }
}
