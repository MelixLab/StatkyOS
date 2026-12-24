param([switch]$Test,[switch]$Rom,[string]$Qemu=$env:STATKY_QEMU)
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
if (!(Test-Path 'build/Statky.img')) { & ./build.ps1 }
if (!$Qemu) {
    foreach ($name in 'qemu-system-i386.exe','qemu-system-x86_64.exe') {
        if (Test-Path "$PSScriptRoot\qemu\$name") { $Qemu="$PSScriptRoot\qemu\$name"; break }
        $candidate=Get-Command $name -ErrorAction Ignore
        if ($candidate) { $Qemu=$candidate.Source; break }
        if (Test-Path "$env:ProgramFiles\qemu\$name") { $Qemu="$env:ProgramFiles\qemu\$name"; break }
    }
}
if (!$Qemu -or !(Test-Path -LiteralPath $Qemu)) {
    throw 'Standard QEMU for Windows required. Install it or pass -Qemu C:\path\qemu-system-x86_64.exe'
}
$opts=@('-machine','pc,vmport=on','-accel','tcg','-cpu','qemu32','-m','64','-vga','std','-net','none')
$firmware=Join-Path (Split-Path -Parent $Qemu) "share"
if (Test-Path "$firmware\bios-256k.bin") { $opts+=@("-L",$firmware) }
if ($Rom) { $opts+=@('-bios','build/test.rom') }
$opts+=@('-drive','file=build/Statky.img,format=raw,if=ide,snapshot=on','-boot','c')
if($Test) { $disk='build/test-data.img' } else { $disk='Documents.img' }
if ($Test -or !(Test-Path $disk)) {
    $volume=[byte[]]::new(1MB)
    [Text.Encoding]::ASCII.GetBytes('STATKY-ATLAS-01').CopyTo($volume,0)
    [IO.File]::WriteAllBytes("$PWD\$disk",$volume)
}
$opts+=@('-drive',"file=$disk,format=raw,if=ide,index=1")

if ($Test) { & node tools/test.js $Qemu @opts }
else { & $Qemu @opts -display gtk -name Statky-0.4 -serial file:build/statky-04.log }
if ($LASTEXITCODE) { throw "QEMU run failed ($LASTEXITCODE)" }





