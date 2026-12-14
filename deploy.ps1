# Собирает проект и раскладывает готовую папку рядом с исходниками:
#   ..\sysmon_widget_bin\sysmon_widget.exe
# Qt в PATH для запуска не требуется.

$ErrorActionPreference = "Stop"

$projectDir = $PSScriptRoot
$buildDir = Join-Path $projectDir "build"
$deployDir = Join-Path (Split-Path -Parent $projectDir) "sysmon_widget_bin"

$qtDir = "C:\Qt\6.11.1\llvm-mingw_64"
$mingwDir = "C:\Qt\Tools\llvm-mingw1706_64"

$env:PATH = "$qtDir\bin;$mingwDir\bin;C:\Qt\Tools\CMake_64\bin;C:\Qt\Tools\Ninja;" + $env:PATH

if (-not (Test-Path (Join-Path $buildDir "CMakeCache.txt"))) {
    cmake -S $projectDir -B $buildDir -G Ninja `
        -DCMAKE_BUILD_TYPE=Release `
        -DCMAKE_PREFIX_PATH=$qtDir
}

cmake --build $buildDir
if ($LASTEXITCODE -ne 0) {
    throw "Сборка завершилась с ошибкой (код $LASTEXITCODE)"
}

if (Test-Path $deployDir) {
    Remove-Item $deployDir -Recurse -Force
}

cmake --install $buildDir --prefix $deployDir | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "Развёртывание завершилось с ошибкой (код $LASTEXITCODE)"
}

# Qt раскладывает DLL в bin\, а exe тоже в bin\. Делаем плоскую папку.
Move-Item (Join-Path $deployDir "bin\*") $deployDir -Force
Remove-Item (Join-Path $deployDir "bin") -Recurse -Force
Set-Content (Join-Path $deployDir "qt.conf") "[Paths]`nPrefix = .`n" -Encoding ASCII
Remove-Item (Join-Path $deployDir "translations") -Recurse -Force -ErrorAction SilentlyContinue

Write-Host "Готово: $(Join-Path $deployDir 'sysmon_widget.exe')"
