param([switch]$Store,[switch]$No3D,[switch]$ChromeTest,[switch]$Test,[switch]$Rom,[string]$Qemu=$env:STATKY_QEMU,[string]$Accel=$env:STATKY_ACCEL)
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
if ($Store) {
    if ($Test -or $ChromeTest -or $Rom) { throw 'Use -Store separately' }
    if (!(Test-Path build/Statky-Chrome.img)) { & ./build.ps1 -ChromeRuntime }
    if (!(Test-Path build/StoreHome.img)) {
        & node tools/mkfs.js build/StoreHome.img 32 --mbr=2048
        if ($LASTEXITCODE) { throw 'Could not prepare store data disk' }
    }
}
if ($ChromeTest -and $Test) { throw 'Use -Test or -ChromeTest separately.' }
$chromeDisk=if($env:STATKY_CHROME_DIR){Join-Path $env:STATKY_CHROME_DIR 'Chrome.img'}elseif(Test-Path 'D:/Statky-build-archive/Chrome.img'){'D:/Statky-build-archive/Chrome.img'}else{'build/ChromeStable/Chrome.img'}
if ($ChromeTest -and !(Test-Path -LiteralPath $chromeDisk)) { throw "Missing $chromeDisk" }
$systemDisk=if($ChromeTest -or $Store){'build/Statky-Chrome.img'}else{'build/Statky.img'}
if (!(Test-Path -LiteralPath $systemDisk)) { & ./build.ps1 -ChromeRuntime:$ChromeTest }
if (!$Qemu) {
    # Prefer the x86_64 build: it is the one compiled with WHPX support.
    foreach ($name in 'qemu-system-x86_64.exe','qemu-system-i386.exe') {
        if (Test-Path "$PSScriptRoot\qemu\$name") { $Qemu="$PSScriptRoot\qemu\$name"; break }
        $candidate=Get-Command $name -ErrorAction Ignore
        if ($candidate) { $Qemu=$candidate.Source; break }
        if (Test-Path "$env:ProgramFiles\qemu\$name") { $Qemu="$env:ProgramFiles\qemu\$name"; break }
    }
}
if (!$Qemu -or !(Test-Path -LiteralPath $Qemu)) {
    throw 'Standard QEMU for Windows required. Install it or pass -Qemu C:\path\qemu-system-x86_64.exe'
}
# TCG software emulation is the default. WHPX is opt-in only (-Accel whpx):
# do NOT enable the HypervisorPlatform Windows feature, it conflicts with
# VMware Workstation on this machine.
if (!$Accel) { $Accel='tcg' }
$accelOpt=$Accel
if ($Accel -eq 'tcg') { $accelOpt='tcg,thread=multi,tb-size=512' }
$cpu='qemu64,+rdrand'
$opts=@('-machine','pc,vmport=on','-accel',$accelOpt,'-cpu',$cpu,'-smp','8','-m','512','-vga','vmware','-netdev','user,id=n0','-device','rtl8139,netdev=n0')
$firmware=Join-Path (Split-Path -Parent $Qemu) "share"
if (Test-Path "$firmware\bios-256k.bin") { $opts+=@("-L",$firmware) }
if ($Rom) { $opts+=@('-bios','build/test.rom') }
$opts+=@('-drive',"file=$systemDisk,format=raw,if=ide,snapshot=on",'-boot','c')
if ($Store) {
    $opts+=@('-drive','file=build/StoreHome.img,format=raw,if=ide,index=1')
    if (Test-Path build/StoreSource.img) {
        $opts+=@('-drive','file=build/StoreSource.img,format=raw,if=ide,index=2,snapshot=on')
    }
} elseif ($ChromeTest) {
    $opts+=@('-drive',"file=$chromeDisk,format=raw,if=ide,index=1,snapshot=on")
} else {
    if($Test) { $disk='build/test-data.img' } else { $disk='Documents-exFAT.img' }
    # 测试包：放进个人盘（D:），供包管理中心的文件选择器选选并安装。
    $pkgs=@()
    foreach ($p in 'demo','notes') {
        if (Test-Path "$PWD\build\$p.pkg") { $pkgs += ,@("$PWD\build\$p.pkg", "/$p.pkg") }
    }
    if ($Test -or !(Test-Path -LiteralPath $disk)) {
        & node tools/mkfs.js "$PWD\$disk" 15 --mbr=2048 @($pkgs | ForEach-Object { "$($_[0])=$($_[1])" })
        if ($LASTEXITCODE) { throw 'mkfs failed' }
    }
    # Existing personal disks must never be reformatted when launching the VM.
    $opts+=@('-drive',"file=$disk,format=raw,if=ide,index=1")
}

if ($Test) { & node tools/test.js $Qemu @opts }
else {
    $log='build/statky-04.log'
    try { $fs=[IO.File]::Open((Join-Path $PWD $log),'OpenOrCreate','Write','None'); $fs.Close() }
    catch { $log="build/statky-04-$(Get-Date -Format HHmmss).log" }
    # The boot framebuffer remains on SVGA. VirGL is an offscreen renderer.
    $display='gtk'
    if (!$No3D -and ((& $Qemu -device help 2>&1 | Out-String) -match 'virtio-gpu-gl-pci')) {
        $opts+=@('-device','virtio-gpu-gl-pci')
        $display='gtk,gl=on,zoom-to-fit=off'
    }
    $opts+=@('-display',$display,'-name','Statky-0.4','-serial',"file:$log")
    if (Get-Command python -ErrorAction SilentlyContinue) { & python tools/store-bridge.py --run $Qemu @opts }
    else { & $Qemu @opts }
}
if ($LASTEXITCODE) { throw "QEMU run failed ($LASTEXITCODE)" }





