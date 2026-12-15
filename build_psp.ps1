# Builds SM64 for the PSP inside Docker.
#
#   .\build_psp.ps1                  -> US version, -O3 (the usual one). Result: build\us_psp\mario64\ (EBOOT.PBP + SM64.PRX)
#   .\build_psp.ps1 -Version eu      -> another version: us (default), jp, eu or sh. Result: build\eu_psp\mario64\
#                                       (needs baserom.<version>.z64 next to the Makefile)
#   .\build_psp.ps1 -Opt O2          -> -O2 without function alignment. Result: build_O2\us_psp\mario64\ (EBOOT.PBP + SM64.PRX)
#   .\build_psp.ps1 -Clean           -> first deletes the build of that version and configuration (the other versions are not touched)
#   .\build_psp.ps1 -Rebuild         -> builds the Docker image again (if you change Dockerfile.psp, or to update the compiler:
#                                       it downloads the newest pspdev/pspdev:latest)
#   .\build_psp.ps1 -Version eu -Release -> besides the normal build, makes the release WITHOUT any data from the ROM (installer on the PSP):
#                                       dist\psp_release\eu\PSP\GAME\SM64_EU\ (copy the PSP folder to the Memory Stick). Only with -Opt O3.
#                                       With -Fast the slow check that nothing from the ROM is left in the template is skipped.
#
# Each configuration has its own build folder, so you can switch between -O3 and -O2 without deleting anything or rebuilding everything.
param(
    [ValidateSet("us", "jp", "eu", "sh")][string]$Version = "us",
    [ValidateSet("O3", "O2")][string]$Opt = "O3",
    [switch]$Clean,
    [switch]$Rebuild,
    [switch]$Release,
    [switch]$Fast
)

$img = "sm64psp"
Set-Location $PSScriptRoot

# 1) the image (only the first time, or with -Rebuild). Sent through stdin: the project folder is not sent as the build context.
docker image inspect $img *> $null
if ($Rebuild -or $LASTEXITCODE -ne 0) {
    Write-Host "Building the $img image ..."
    Get-Content Dockerfile.psp | docker build --pull -t $img -
    if ($LASTEXITCODE -ne 0) { Write-Host "Building the image failed"; exit 1 }
}

# 2) build folder and options of each configuration (the Makefile reads PSP_OPT / PSP_FALIGN from the environment)
if ($Opt -eq "O2") {
    $buildDir = "build_O2"
    $envArgs = @("-e", "PSP_OPT=-O2", "-e", "PSP_FALIGN=")
} else {
    $buildDir = "build"
    $envArgs = @()
}

$outDir = "$buildDir\${Version}_psp"
if ($Clean -and (Test-Path $outDir)) {
    Write-Host "Deleting $outDir ..."
    Remove-Item -Recurse -Force $outDir
}

# check the ROMs it needs before starting
$roms = @("baserom.$Version.z64")
foreach ($r in $roms) {
    if (-not (Test-Path $r)) { Write-Host "$r is missing (it must be next to the Makefile, with that exact name)"; exit 1 }
}

# 3) build
$jobs = $env:NUMBER_OF_PROCESSORS
if (-not $jobs) { $jobs = 8 }
$target = "pbp"
$extra = @()
if ($Release) {
    if ($Opt -ne "O3") { Write-Host "-Release can only be used with -Opt O3"; exit 1 }
    $target = "release"
    if ($Fast) { $extra += "FAST=1" }
}
docker run --rm @envArgs -v "${PWD}:/sm64" -w /sm64 $img make TARGET_PSP=1 $target VERSION=$Version "-j$jobs" "BUILD_DIR_BASE=$buildDir" @extra
if ($LASTEXITCODE -ne 0) { Write-Host "The build failed"; exit 1 }

Write-Host ""
Write-Host "Done: $buildDir\${Version}_psp\mario64\  (copy EBOOT.PBP and SM64.PRX together to the same folder on the PSP)"
if ($Release) {
    Write-Host "Release without ROM data: dist\psp_release\$Version\PSP\GAME\SM64_$($Version.ToUpper())\  (copy the PSP folder to the Memory Stick; the ROM goes in data\)"
}
