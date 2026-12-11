<#
.SYNOPSIS
  Builds Afterglow for Windows: windows\build\afterglow.exe with the Qt runtime
  and the app's QML (in shell\) next to it.

.EXAMPLE
  .\windows\build.ps1
  .\windows\build.ps1 -Qt C:\Qt\6.8.3\msvc2022_64 -Run
#>
param(
    [string]$Qt = $env:AFTERGLOW_QT,
    [ValidateSet('Release', 'Debug', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [switch]$Run
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$build = Join-Path $here 'build'

# ---- Qt
if (-not $Qt) {
    $Qt = Get-ChildItem 'C:\Qt\6.*\msvc2022_64' -Directory -ErrorAction SilentlyContinue |
        Sort-Object { [version]($_.Parent.Name) } -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $Qt -or -not (Test-Path "$Qt\bin\windeployqt.exe")) {
    throw "Qt 6 (msvc2022_64) not found. Pass -Qt C:\Qt\<version>\msvc2022_64 or set AFTERGLOW_QT."
}
Write-Host "Qt: $Qt"

# ---- MSVC environment (cl, link, Windows SDK)
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw 'Visual Studio 2022 (Build Tools with C++) not found.' }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Visual Studio has no C++ tools: add the "Desktop development with C++" workload.' }
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $env:PATH = "$(Split-Path $vswhere);$env:PATH"   # vcvars runs vswhere itself
    cmd /c "`"$vcvars`" >nul 2>nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}

# ---- CMake + Ninja (winget puts them on PATH only for new shells)
foreach ($p in "$env:ProgramFiles\CMake\bin", "$env:LOCALAPPDATA\Microsoft\WinGet\Links") {
    if ((Test-Path $p) -and ($env:PATH -notlike "*$p*")) { $env:PATH = "$p;$env:PATH" }
}
$generator = if (Get-Command ninja -ErrorAction SilentlyContinue) { 'Ninja' } else { 'NMake Makefiles' }
# An existing build folder keeps the generator it was configured with.
$cache = Join-Path $build 'CMakeCache.txt'
if (Test-Path $cache) {
    $line = Select-String -Path $cache -Pattern '^CMAKE_GENERATOR:INTERNAL=(.+)$' | Select-Object -First 1
    if ($line) { $generator = $line.Matches[0].Groups[1].Value }
}

cmake -S $here -B $build -G $generator "-DCMAKE_BUILD_TYPE=$Config" "-DCMAKE_PREFIX_PATH=$Qt"
if ($LASTEXITCODE) { throw 'cmake configure failed' }
cmake --build $build
if ($LASTEXITCODE) { throw 'build failed' }

# ---- Qt runtime next to the exe (QML imports are found by scanning the QML)
$deployMode = if ($Config -eq 'Debug') { '--debug' } else { '--release' }
& "$Qt\bin\windeployqt.exe" $deployMode --no-translations --no-system-d3d-compiler `
    --qmldir (Join-Path $here '..') --qmldir (Join-Path $here 'qml') `
    (Join-Path $build 'afterglow.exe') | Out-Null
if ($LASTEXITCODE) { throw 'windeployqt failed' }

Write-Host ""
Write-Host "Built: $build\afterglow.exe" -ForegroundColor Green
if ($Run) { & (Join-Path $build 'afterglow.exe') --debug }
