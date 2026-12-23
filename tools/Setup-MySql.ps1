#requires -Version 7.2
# MySQL Community Server. 本机单工位实例，仅供当前 Windows 用户使用。
[CmdletBinding()]
param(
    [ValidatePattern('^visionstation(_test_[a-z0-9_]{1,13})?$')][string]$Name='visionstation',
    [string]$Config,
    [ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$TestInstance,
    [ValidateSet('measurements','placements')][string]$InjectFailure,
    [switch]$OptimizeHistory,
    [switch]$SdkOnly,
    [switch]$Console,
    [switch]$Stop
)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
$OutputEncoding=[Text.UTF8Encoding]::new($false)
$project=Split-Path -Parent $PSScriptRoot
if ($TestInstance -and !$Stop -and !$Name.StartsWith('visionstation_test_')) {
    throw '隔离实例只接受独立的测试库'
}
if ($InjectFailure -and (!$TestInstance -or $Stop -or $SdkOnly -or $Console -or !$Name.StartsWith('visionstation_test_'))) {
    throw '故障注入只允许用于隔离实例中新建的测试库'
}
if ($OptimizeHistory -and ($Stop -or $SdkOnly -or $Console -or $InjectFailure)) {
    throw '补充历史查询索引时请勿同时指定其他操作'
}
if ($Stop -and ($Console -or $SdkOnly -or $Config -or $Name -ne 'visionstation')) {
    throw '停止本机实例时请单独使用 -Stop'
}
$package='mysql-8.4.13.1-winx64'
$dep=Join-Path $project 'third_party/mysql'
$base=Join-Path $dep $package
$server=Join-Path $base 'bin/mysqld.exe'
$client=Join-Path $base 'bin/mysql.exe'
if (!(Test-Path -LiteralPath $server)) {
    New-Item -ItemType Directory -Path $dep -Force | Out-Null
    $zip=Join-Path $dep ($package+'.zip')
    if (!(Test-Path -LiteralPath $zip)) {
        Invoke-WebRequest -Uri ("https://cdn.mysql.com/Downloads/MySQL-8.4/"+$package+'.zip') -OutFile ($zip+'.part')
        Move-Item -LiteralPath ($zip+'.part') -Destination $zip
    }
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne 'B96B13299BD0E74DEAF543AE77D7AEA5DAC57BFAE24AE30902D8899912A43382') {
        throw "安装包校验失败 $zip"
    }
    & tar.exe -xf $zip -C $dep
    if ($LASTEXITCODE) { throw '解压 MySQL 失败' }
}
if ($SdkOnly) { Write-Host $base; return }
$root=Join-Path $env:LOCALAPPDATA 'VisionStation'
$productionConfig=Join-Path $root 'data/station.mysql.ini'
$port=13306
if ($TestInstance) {
    $root=Join-Path $project "build/$TestInstance/runtime"
    $port=15367
}
$instance=Join-Path $root 'mysql-local'
$ini=Join-Path $instance 'my.ini'
$vault=Join-Path $instance 'admin.dpapi'
if ($Stop -and !(Test-Path -LiteralPath $vault)) { throw '没有当前用户管理的本机实例' }
$Name=$Name.ToLowerInvariant()
if ($Name -eq 'visionstation') {
    if ($Config) { throw '正式库只允许使用默认本地配置' }
    $Config=Join-Path $root 'data/station.mysql.ini'
} elseif (!$Config -or !$Config.EndsWith('.mysql.ini') -or
          [IO.Path]::GetFullPath($Config) -eq $productionConfig) {
    throw '测试库需要单独的 -Config 路径，文件名以 .mysql.ini 结尾'
}
$Config=[IO.Path]::GetFullPath($Config)
function New-StationPassword {
    [Convert]::ToHexString([Security.Cryptography.RandomNumberGenerator]::GetBytes(24))+'a!9M'
}
function Protect-StationPassword([string]$Value) {
    ConvertFrom-SecureString (ConvertTo-SecureString $Value -AsPlainText -Force)
}
function Write-StationFile([string]$Path,[string[]]$Lines) {
    [IO.File]::WriteAllLines($Path,$Lines,[Text.UTF8Encoding]::new($false))
}
function Test-StationPort {
    $conn=[Net.Sockets.TcpClient]::new()
    try { $conn.Connect('127.0.0.1',$port); return $true } catch { return $false } finally { $conn.Dispose() }
}
$fresh=!(Test-Path -LiteralPath $instance)
if ($fresh) {
    if (Test-StationPort) { throw "本机端口 $port 已占用" }
    New-Item -ItemType Directory -Path $instance | Out-Null
    $sid=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    & icacls.exe $instance /inheritance:r /grant:r ("*"+$sid+":(OI)(CI)F") "*S-1-5-18:(OI)(CI)F" | Out-Null
    if ($LASTEXITCODE) { throw '无法保护本地实例目录' }
    $where=$instance.Replace('\','/')
    Write-StationFile $ini @('[mysqld]', ('basedir="'+$base.Replace('\','/')+'"'), ('datadir="'+$where+'/data"'),
        ('log-error="'+$where+'/server.log"'), "port=$port", 'bind-address=127.0.0.1', 'mysqlx=0',
        'character-set-server=utf8mb4', 'collation-server=utf8mb4_0900_bin',
        'secure-file-priv=NULL', 'local-infile=0', 'innodb-buffer-pool-size=128M', 'skip-log-bin')
    Write-StationFile $vault @((Protect-StationPassword (New-StationPassword)))
    & $server "--defaults-file=$ini" --initialize-insecure
    if ($LASTEXITCODE) { throw "初始化失败，请查看 $instance/server.log" }
} elseif (!(Test-Path -LiteralPath $vault) -or !(Test-Path -LiteralPath $ini)) {
    throw "目录已有其他数据，未覆盖 $instance"
}
$secret=ConvertTo-SecureString ([IO.File]::ReadAllText($vault).Trim())
$admin=[Net.NetworkCredential]::new('',$secret).Password
$token=[guid]::NewGuid().ToString('N')
$auth=Join-Path $instance ($token+'.cnf')
$init=Join-Path $instance ($token+'.sql')
try {
    Write-StationFile $auth @('[client]','user=root',"password=$admin",'host=127.0.0.1',"port=$port",'protocol=TCP')
    $options=@("--defaults-file=$auth",'--default-character-set=utf8mb4','--batch','--skip-column-names','--connect-timeout=2')
    if ($Stop) {
        if (!(Test-StationPort)) { Write-Host '本机实例已停止'; return }
        $active=& $client @options "--execute=SELECT COUNT(*) FROM performance_schema.threads WHERE type='FOREGROUND' AND processlist_id<>connection_id() AND processlist_command<>'Daemon'"
        if ($LASTEXITCODE -or $active -ne '0') { throw '还有活动连接，请先关闭上位机和数据库客户端' }
        & (Join-Path $base 'bin/mysqladmin.exe') "--defaults-file=$auth" shutdown
        if ($LASTEXITCODE) { throw '本机 MySQL 停止失败' }
        Write-Host '本机实例已停止'
        return
    }
    if (!(Test-StationPort)) {
        $arguments=@('--defaults-file="'+$ini+'"')
        if ($fresh) {
            Write-StationFile $init @("ALTER USER 'root'@'localhost' IDENTIFIED BY '$admin';")
            $arguments+=('--init-file="'+$init+'"')
        }
        $process=Start-Process -FilePath $server -ArgumentList $arguments -WorkingDirectory $instance -WindowStyle Hidden -PassThru
        for ($i=0; $i -lt 80 -and !(Test-StationPort) -and !$process.HasExited; $i++) { Start-Sleep -Milliseconds 250 }
    }
    & $client @options '--execute=SELECT 1' | Out-Null
    if ($LASTEXITCODE) { throw "MySQL 未就绪，请查看 $instance/server.log" }
    if ($Console) {
        $settings=Get-Content -LiteralPath $Config | Select-Object -Skip 1 | ConvertFrom-StringData
        if ($settings.database -ne $Name -or $settings.user -ne $Name) { throw '配置与本机账号不一致' }
        $credential=ConvertTo-SecureString $settings.secret
        $pass=[Net.NetworkCredential]::new('',$credential).Password
        Write-StationFile $auth @('[client]',"user=$Name","password=$pass",'host=127.0.0.1',"port=$port",'protocol=TCP')
        & $client "--defaults-file=$auth" --default-character-set=utf8mb4 --safe-updates $Name
        if ($LASTEXITCODE) { throw '本机 MySQL 客户端执行失败' }
        return
    }
    if (Test-Path -LiteralPath $Config) {
        if ($InjectFailure) { throw '故障注入必须使用全新的测试配置' }
        if (!(Select-String -LiteralPath $Config -Pattern "^database=$Name$" -Quiet)) { throw "配置已被占用 $Config" }
        & $client @options $Name '--execute=SELECT version_no FROM station_schema WHERE id=1' | Out-Null
        if ($LASTEXITCODE) { throw "已有配置的库未就绪，未覆盖 $Name" }
        if ($OptimizeHistory) {
            $key=& $client @options $Name "--execute=SELECT COUNT(*) FROM information_schema.statistics WHERE table_schema=DATABASE() AND table_name='batches' AND index_name='batch_stats'"
            if ($LASTEXITCODE) { throw '无法检查历史查询索引' }
            if ($key -eq '0') {
                & $client @options $Name '--execute=ALTER TABLE batches ADD INDEX batch_stats(planned_count,batch_no,plc_batch), ALGORITHM=INPLACE, LOCK=NONE'
                if ($LASTEXITCODE) { throw '无法在线补充索引，未切换到锁表方式' }
                Write-Host "已添加 $Name.batches 的历史查询索引"
            }
        }
        Write-Host "已保留现有库 $Name 和配置 $Config"
        return
    }
    function Invoke-StationSql([string]$Sql,[string[]]$Extra=@()) {
        $Sql | & $client @options @Extra
        if ($LASTEXITCODE) { throw "建库失败，已有数据已保留 $Name" }
    }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Config) | Out-Null
    Invoke-StationSql "CREATE DATABASE $Name CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_bin;"
    Invoke-StationSql ([IO.File]::ReadAllText((Join-Path $project 'src/database/schema-mysql.sql'))) @($Name)
    if ($InjectFailure) {
        Invoke-StationSql "CREATE TRIGGER test_write_failure BEFORE INSERT ON $InjectFailure FOR EACH ROW SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='injected write failure';" @($Name)
    }
    $pass=New-StationPassword
    $account="'$Name'@'127.0.0.1'"
    Invoke-StationSql "CREATE USER $account IDENTIFIED BY '$pass';"
    # 库级 GRANT 中的下划线是通配符。逐表授权，避免测试账号访问正式库。
    $grants=@()
    foreach ($table in 'station_schema','v_batch_summary','v_tray_history','recipes','recipe_versions','batches',
             'trays','slots','defects','measurements','placements','alarms','operation_logs','station_events','system_logs') {
        $access='SELECT'
        if ($table -notin 'station_schema','v_batch_summary','v_tray_history') { $access+=',INSERT' }
        if ($table -in 'recipes','batches','trays','alarms') { $access+=',UPDATE' }
        $grants+="GRANT $access ON $Name.$table TO $account;"
    }
    Invoke-StationSql ($grants -join [char]10)
    Write-StationFile $Config @('[mysql]','host=127.0.0.1',"port=$port","database=$Name","user=$Name",
        ('secret='+(Protect-StationPassword $pass)),'local=true',('server='+$server.Replace('\','/')))
    Write-Host "MySQL 127.0.0.1 / $port / $Name 已就绪 $Config"
} finally {
    foreach ($temp in $init,$auth) {
        if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp }
    }
}
