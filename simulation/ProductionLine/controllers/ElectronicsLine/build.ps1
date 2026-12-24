param([string]$Output = "$PSScriptRoot\ElectronicsLine.exe",[switch]$Acceptance)
$ErrorActionPreference = "Stop"
$homeDir = if ($env:WEBOTS_HOME) { $env:WEBOTS_HOME } else { "$PSScriptRoot\..\..\..\..\Webots" }
$wb = (Resolve-Path -LiteralPath $homeDir).Path
$bin = "$wb\msys64\ucrt64\bin"
$common = (Resolve-Path -LiteralPath "$PSScriptRoot\..\TrayTransfer").Path
$lab = (Resolve-Path -LiteralPath "$PSScriptRoot\..\..\..\VirtualCameraLab").Path
$arv = "$lab\build\ucrt64"
$dest = Split-Path -Parent ([IO.Path]::GetFullPath($Output))
New-Item -ItemType Directory -Path $dest -Force | Out-Null
& python -X utf8 "$PSScriptRoot\line_profiles.py" $dest
if ($LASTEXITCODE) { throw "GenICam profile generation failed" }
# Compile only the shared units, excluding both standalone entry points and test programs.
$sources = @(Get-Content -LiteralPath "$common\shared-sources.txt" | ForEach-Object { Join-Path $common $_ })
$device = Join-Path $lab 'simulator'
$sources += @(Get-Content -LiteralPath "$device\device-sources.txt" | ForEach-Object { Join-Path $device $_ })
$previous = $env:Path
try {
    $env:Path = "$bin\cpp;$bin;$wb\msys64\usr\bin;$previous"
    $flags = @('-std=c++17', '-O2', '-Wall', '-Wextra', '-DELECTRONICS_LINE', "-I$common", "-I$PSScriptRoot",
               "-I$wb\include\controller\cpp", "-I$wb\include\controller\c")
    $flags += @("-I$lab\simulator", "-I$arv\include\aravis-0.8", "-I$arv\include\glib-2.0",
                "-I$arv\lib\glib-2.0\include", "-I$arv\include\libxml2")
    if ($Acceptance) { $flags += '-DLINE_ACCEPTANCE' }
    $libs = @("$wb\lib\controller\CppController.dll", "$wb\lib\controller\Controller.dll",
              "-L$arv\lib",'-laravis-0.8','-lgobject-2.0','-lglib-2.0','-lgio-2.0','-lws2_32')
    & "$bin\g++.exe" @flags "$PSScriptRoot\ElectronicsLine.cpp" "$PSScriptRoot\TrayScanner.cpp" @sources @libs -o $Output
    if ($LASTEXITCODE -ne 0) { throw "ElectronicsLine compilation failed" }
    Copy-Item -Path "$arv\bin\*.dll" -Destination $dest -Force
    foreach ($dll in @("libgcc_s_seh-1","libstdc++-6","libwinpthread-1")) {
        Copy-Item -LiteralPath "$bin\cpp\$dll.dll" -Destination $dest -Force
    }
    foreach ($dll in @("libffi-8","libiconv-2","libintl-8","libpcre2-8-0","libz-1","zlib1")) {
        Copy-Item -LiteralPath "$bin\$dll.dll" -Destination $dest -Force
    }
} finally {
    $env:Path = $previous
}
