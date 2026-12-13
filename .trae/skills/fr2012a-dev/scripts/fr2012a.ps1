# FR2012A build helper for wireless/bridge_fw (arm-none-eabi + MSYS make)
# Usage:
#   .\fr2012a.ps1 -Target keyboard
#   .\fr2012a.ps1 -Target both -Clean
#   .\fr2012a.ps1 -Target dongle -Log 0
#   .\fr2012a.ps1 -Target images
param(
    [ValidateSet('keyboard', 'dongle', 'both', 'images', 'clean')]
    [string]$Target = 'keyboard',

    [switch]$Clean,

    [ValidateSet('0', '1')]
    [string]$Log = '1',

    [string]$Chip = 'fr2012a',

    # Optional overrides
    [string]$RepoRoot = '',
    [string]$Toolchain = 'C:\ChibiStudio\tools\GNU Tools ARM Embedded\11.3 2022.08\bin',
    [string]$MakeDir = 'D:\QMK_MSYS\usr\bin'
)

$ErrorActionPreference = 'Stop'

function Resolve-RepoRoot {
    if ($RepoRoot -ne '') { return (Resolve-Path $RepoRoot).Path }
    # <repo>\.trae\skills\fr2012a-dev\scripts
    $p = $PSScriptRoot
    for ($i = 0; $i -lt 4; $i++) { $p = Split-Path $p -Parent }
    return $p
}

$root = Resolve-RepoRoot
$fw = Join-Path $root 'wireless\bridge_fw'
if (-not (Test-Path $fw)) { throw "bridge_fw not found under $root" }

if (-not (Get-Command arm-none-eabi-gcc -ErrorAction SilentlyContinue)) {
    if (-not (Test-Path (Join-Path $Toolchain 'arm-none-eabi-gcc.exe'))) {
        throw "arm-none-eabi-gcc not found. Set -Toolchain to the bin dir of Arm GNU Toolchain."
    }
    $env:PATH = "$Toolchain;$env:PATH"
}

if (-not (Get-Command make -ErrorAction SilentlyContinue)) {
    if (-not (Test-Path (Join-Path $MakeDir 'make.exe'))) {
        throw "make not found. Set -MakeDir to the MSYS usr\bin dir."
    }
    $env:PATH = "$MakeDir;$env:PATH"
}

Write-Host "repo      : $root"
Write-Host "firmware  : $fw"
Write-Host "cc        : $((Get-Command arm-none-eabi-gcc).Source)"
Write-Host "make      : $((Get-Command make).Source)"
Write-Host "target    : $Target  chip=$Chip  log=$Log"
Write-Host ''

if ($Clean -or $Target -eq 'clean') {
    Write-Host '>> make clean'
    # 原生程序把 warning 写到 stderr，PS 5.1 在 Stop 模式下会误判为异常中止；
    # 仅对原生调用降级，失败仍以 $LASTEXITCODE 判定。
    $ErrorActionPreference = 'Continue'
    & make -C $fw clean
    $ErrorActionPreference = 'Stop'
    if ($LASTEXITCODE -ne 0) { throw "make clean failed ($LASTEXITCODE)" }
    if ($Target -eq 'clean') { exit 0 }
}

$makeTarget = $Target
Write-Host ">> make $makeTarget CHIP=$Chip LOG=$Log"
$ErrorActionPreference = 'Continue'
& make -C $fw $makeTarget "CHIP=$Chip" "LOG=$Log"
$code = $LASTEXITCODE
$ErrorActionPreference = 'Stop'
if ($code -ne 0) { throw "make failed ($code)" }

$build = Join-Path $fw 'build'
$suffix = if ($Log -eq '0') { '-release' } else { '' }
$roles = switch ($Target) {
    'keyboard' { @('keyboard') }
    'dongle'   { @('dongle') }
    'both'     { @('keyboard', 'dongle') }
    'images'   { @('keyboard', 'dongle') }
    default    { @('keyboard') }
}

Write-Host ''
foreach ($r in $roles) {
    $dir = Join-Path $build ("$r-$Chip$suffix")
    if (-not (Test-Path $dir)) { continue }
    $elf = Join-Path $dir ("bridge_$r.elf")
    $bin = Join-Path $dir ("bridge_$r.bin")
    $hex = Join-Path $dir ("bridge_$r.hex")
    if (Test-Path $bin) {
        $kb = [math]::Round((Get-Item $bin).Length / 1KB, 1)
        Write-Host ("[{0}] bin {1} KB" -f $r, $kb)
        Write-Host "  elf : $elf"
        Write-Host "  hex : $hex"
        Write-Host "  bin : $bin"
    }
}

Write-Host ''
Write-Host 'Flash: FREQCHIP_Download over UART (tool TX->PA0, RX->PA1), load the .bin,'
Write-Host '       power-cycle the board to handshake, then start burning.'
Write-Host '       J-Link alternative: PC6=SWCLK, PC7=SWO, FR8000.FLM.'
