param(
    [Parameter(Mandatory = $false)]
    [string]$ObsBuildDir = "",
    [Parameter(Mandatory = $false)]
    [string]$Config = "RelWithDebInfo",
    [Parameter(Mandatory = $false)]
    [string]$DropboxClientId = "",
    [Parameter(Mandatory = $false)]
    [string]$GDriveClientId = "",
    [switch]$UseLocalObsDeps,
    [switch]$InstallToProgramData
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot

Write-Host "==> Compilando OBS Cloud Mirror ($Config)..." -ForegroundColor Cyan

$BuildDir = Join-Path $Root "build_x64"
$CmakeArgs = @(
    "-S", $Root,
    "-B", $BuildDir,
    "-DBUILD_UNIT_TESTS=OFF"
)

if ($UseLocalObsDeps) {
    $CmakeArgs += @("-G", "Ninja", "-DCMAKE_BUILD_TYPE=$Config", "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded", "-DUSE_LOCAL_OBS_DEPS=ON")
} elseif (-not [string]::IsNullOrWhiteSpace($ObsBuildDir)) {
    $CmakeArgs += @("-G", "Visual Studio 17 2022", "-A", "x64", "-DCMAKE_PREFIX_PATH=$ObsBuildDir")
} else {
    Write-Warning "Especifica -UseLocalObsDeps o -ObsBuildDir."
    exit 1
}

if ($DropboxClientId)  { $CmakeArgs += "-DCLOUD_MIRROR_DROPBOX_CLIENT_ID=$DropboxClientId" }
if ($GDriveClientId)   { $CmakeArgs += "-DCLOUD_MIRROR_GDRIVE_CLIENT_ID=$GDriveClientId" }

cmake @CmakeArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($UseLocalObsDeps) {
    cmake --build $BuildDir
} else {
    cmake --build $BuildDir --config $Config
}
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($InstallToProgramData) {
    $Dest = "C:\ProgramData\obs-studio\plugins\obs-cloud-mirror"
    $BinDest = Join-Path $Dest "bin\64bit"
    $DataDest = Join-Path $Dest "data"
    $DllPath = if ($UseLocalObsDeps) { Join-Path $BuildDir "obs-cloud-mirror.dll" } else { Join-Path $BuildDir "$Config\obs-cloud-mirror.dll" }
    New-Item -ItemType Directory -Force -Path $BinDest, $DataDest | Out-Null
    Copy-Item $DllPath -Destination $BinDest -Force
    Copy-Item (Join-Path $Root "data\*") -Destination $DataDest -Recurse -Force
    Write-Host "==> Plugin instalado en $Dest" -ForegroundColor Green
}
