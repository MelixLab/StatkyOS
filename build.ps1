param([string]$Bin=$env:STATKY_LLVM,[switch]$RefreshFont,[switch]$TestHang,[switch]$TestCrash)
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
if (!$Bin) {
    $Bin = Get-ChildItem 'D:\Android\Sdk\ndk\*\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe' -ErrorAction Ignore | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty DirectoryName
    if (!$Bin) { $Bin = Split-Path (Get-Command clang.exe).Source }
}
function Invoke-Compiler($tool, [string[]]$options) {
    & "$Bin\$tool.exe" @options
    if ($LASTEXITCODE) { throw "$tool failed" }
}
New-Item -ItemType Directory build -Force | Out-Null
if ($RefreshFont -or !(Test-Path build/font.bin) -or (Get-ChildItem user,tools -Recurse -File | Where-Object LastWriteTime -gt (Get-Item build/font.bin).LastWriteTime)) { & ./tools/font.ps1 }
if ($RefreshFont -or !(Test-Path build/fontmono.bin) -or (Get-ChildItem user,tools -Recurse -File | Where-Object LastWriteTime -gt (Get-Item build/fontmono.bin).LastWriteTime)) { & ./tools/fontmono.ps1 }
$flags = '--target=i386-none-elf','-march=i586','-Os','-ffreestanding','-fno-pic','-fno-stack-protector','-fno-asynchronous-unwind-tables','-mno-sse','-mno-mmx','-mstack-alignment=4','-Wall','-Wextra','-Werror','-c'
function New-Binary($name,$sources,$link,[switch]$Kernel64) {
    $objs = foreach($src in $sources){
        $obj="build/$([IO.Path]::GetFileNameWithoutExtension($src)).o"
        $extra=@()
        if($Kernel64){$extra=@('--target=x86_64-none-elf','-march=x86-64','-mno-mmx','-mno-sse','-mno-red-zone','-fno-pic','-mcmodel=small','-Wno-int-to-pointer-cast','-Wno-pointer-to-int-cast','-Wno-unused-but-set-global','-Wno-unterminated-string-initialization')}
        elseif($src -like 'user/*'){$extra=@('-DUSER')}
        Invoke-Compiler clang ($flags+$extra+@($src,'-o',$obj))
        $obj
    }
    $em=if($Kernel64){'elf_x86_64'}else{'elf_i386'}
    Invoke-Compiler ld.lld (@('-m',$em,'--build-id=none','--image-base=0','-o',"build/$name.elf")+$link+@($objs))
    Invoke-Compiler llvm-objcopy @('-O','binary',"build/$name.elf","build/$name.bin")
}
New-Binary boot @('boot/start.S') @('-Ttext=0x7c00')
function New-PE($name,$src,$base,$entry) {
    $out="build/system/$name"
    if($entry -eq 'app') {
        $opt=@('--target=x86_64-pc-windows-msvc','-march=x86-64','-mno-sse','-mno-mmx','-mno-red-zone','-Os','-ffreestanding','-fno-stack-protector','-mno-stack-arg-probe','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-but-set-global','-Wno-int-to-pointer-cast','-Wno-pointer-to-int-cast','-Iuser','-DUSER','-c')
        $extra=@()
        if($name -ne 'Beacon.exe' -and $name -ne 'Hello.exe'){$extra+='build/font64.obj'}
        Invoke-Compiler clang ($opt+@($src,'-o',"build/$name.obj"))
        Invoke-Compiler ld.lld (@('-flavor','link','/machine:x64','/nodefaultlib','/fixed','/subsystem:native','/timestamp:0',"/entry:$entry","/base:$base","/out:$out","build/$name.obj")+$extra)
    } else {
        $opt=@('--target=x86_64-pc-windows-msvc','-march=x86-64','-mno-sse','-mno-mmx','-mno-red-zone','-Os','-ffreestanding','-fno-stack-protector','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-int-to-pointer-cast','-Wno-pointer-to-int-cast','-Iuser','-c')
        Invoke-Compiler clang ($opt+@($src,'-o',"build/$name.obj"))
        Invoke-Compiler ld.lld (@('-flavor','link','/machine:x64','/nodefaultlib','/fixed','/subsystem:native','/timestamp:0',"/entry:$entry","/base:$base","/out:$out","build/$name.obj"))
    }
}
New-Item -ItemType Directory build/system -Force | Out-Null
& node tools/icons.js
if ($LASTEXITCODE) {throw "Icon build failed"}
& node tools/iconlib.js
if ($LASTEXITCODE) {throw "Icon library build failed"}
Invoke-Compiler clang @('--target=x86_64-pc-windows-msvc','-c','user/font.S','-o','build/font64.obj')
New-PE Canvas.sys drivers/display.c 0x300000 DriverEntry
New-PE Pointer.sys drivers/input.c 0x340000 DriverEntry
New-PE Net.sys drivers/net.c 0x380000 DriverEntry
New-PE Beacon.exe user/beacon.c 0x4000000 app
New-PE Dwm.exe user/dwm.c 0x4000000 app
New-PE Desktop.exe user/desktop.c 0x4000000 app
New-PE Memo.exe user/notes.c 0x4000000 app
New-PE Atlas.exe user/files.c 0x4000000 app
New-PE Pulse.exe user/taskmgr.c 0x4000000 app
New-PE Settings.exe user/settings.c 0x4000000 app
New-PE Tools.exe user/tools.c 0x4000000 app
New-PE Viewer.exe user/viewer.c 0x4000000 app
New-PE Terminal.exe user/terminal.c 0x4000000 app
New-PE Bench.exe user/bench.c 0x4000000 app
New-PE Package.exe user/package.c 0x4000000 app
New-PE Browser.exe user/browser.c 0x4000000 app
New-PE NetSvc.exe user/netsvc.c 0x4000000 app
New-PE Hello.exe user/hello.c 0x4000000 app
$atlas=[IO.File]::ReadAllBytes("$PWD\build\font.bin")
$offset=4+2*[BitConverter]::ToInt32($atlas,0)
[IO.File]::WriteAllBytes("$PWD\build\emergency.bin",[byte[]]$atlas[$offset..($offset+18904)])
# Only include the 14px glyphs used by the independent recovery dialog.
$glyphs = [IO.File]::ReadAllText("$PWD/user/recovery.h") + '窗口管理器 (Dwm.exe)'
$keys = [Collections.Generic.List[byte]]::new()
$rows = [Collections.Generic.List[byte]]::new()
for($i=0;$i -lt ($offset-4)/2;$i++){
    $ch=[BitConverter]::ToChar($atlas,4+2*$i)
    if($glyphs.Contains([string]$ch)){
        $keys.AddRange([BitConverter]::GetBytes($ch))
        $start=$offset+199*$i
        $rows.AddRange([byte[]]$atlas[$start..($start+198)])
    }
}
[IO.File]::WriteAllBytes("$PWD/build/rescue-font.bin",[byte[]]([BitConverter]::GetBytes([int]($keys.Count/2))+$keys.ToArray()+$rows.ToArray()))
New-Binary kernel @('kernel/rescue.c','kernel/entry32.S','kernel/entry.S','kernel/core.c','kernel/drivers.c','drivers/virgl.c','kernel/hardware.c','kernel/loader.c','kernel/fs.c','kernel/pkg.c','kernel/panic.c') @('-T','kernel/layout.ld') -Kernel64

# Disk 0: legacy 512-byte boot sector + kernel payload at LBA 0..1023, with an
# MBR partition entry inside sector 0 pointing at the StatFS volume at LBA 1024.
$boot=[IO.File]::ReadAllBytes("$PWD\build\boot.bin")
$payload=[IO.File]::ReadAllBytes("$PWD\build\kernel.bin")
if ($boot.Length -ne 512 -or $boot[510] -ne 85 -or $boot[511] -ne 170 -or $payload.Length -gt 262144) {throw 'Invalid image layout'}
function New-Volume($offsetSectors,$mods){
    $vol="$PWD\build\vol.img"
    $rel=@($mods | ForEach-Object {
        $p=$_[0]
        if($p.StartsWith($PWD.Path+'\')){$p=$p.Substring($PWD.Path.Length+1)}
        "$p=$($_[1])"
    })
    & node tools/mkfs.js $vol 25 "--mbr=1024" @rel | Out-Host
    if ($LASTEXITCODE) {throw "mkfs failed"}
    $bytes=[IO.File]::ReadAllBytes($vol)
    $off=$offsetSectors*512
    [Array]::Copy($bytes,$off,$image,$off,$bytes.Length-$off)
    [Array]::Copy($bytes,446,$image,446,16)
}
function New-DiskImage($mods){
    $img=[byte[]]::new(26MB)
    $boot.CopyTo($img,0)
    $payload.CopyTo($img,512)
    $script:image=$img
    New-Volume 1024 $mods
    return ,$img
}
$mods=@(
    @("$PWD\build\system\Canvas.sys",'/System/Drivers/Canvas.sys'),
    @("$PWD\build\system\Pointer.sys",'/System/Drivers/Pointer.sys'),
    @("$PWD\build\system\Net.sys",'/System/Drivers/Net.sys'),
    @("$PWD\build\system\Dwm.exe",'/System/Apps/Dwm.exe'),
    @("$PWD\build\system\Desktop.exe",'/System/Apps/Desktop.exe'),
    @("$PWD\build\system\Memo.exe",'/System/Apps/Memo.exe'),
    @("$PWD\build\system\Pulse.exe",'/System/Apps/Pulse.exe'),
    @("$PWD\build\system\Atlas.exe",'/System/Apps/Atlas.exe'),
    @("$PWD\build\system\Beacon.exe",'/System/Apps/Beacon.exe'),
    @("$PWD\build\system\Settings.exe",'/System/Apps/Settings.exe'),
    @("$PWD\build\system\Tools.exe",'/System/Apps/Tools.exe'),
    @("$PWD\build\system\Viewer.exe",'/System/Apps/Viewer.exe'),
    @("$PWD\build\system\Terminal.exe",'/System/Apps/Terminal.exe'),
    @("$PWD\build\system\Bench.exe",'/System/Apps/Bench.exe'),
    @("$PWD\build\system\Package.exe",'/System/Apps/Package.exe'),
    @("$PWD\build\system\Browser.exe",'/System/Apps/Browser.exe'),
    @("$PWD\docs\demo.html",'/System/Docs/demo.html'),
    @("$PWD\build\system\NetSvc.exe",'/System/Apps/NetSvc.exe'),
    @("$PWD\build\system\Hello.exe",'/System/Apps/Hello.exe')
)
# Icon library source files shipped with the system: C:\System\Icons
$icons = Get-ChildItem "$PWD\icon\svg\dark" -Filter *.svg | Where-Object { $_.Name.Length -le 27 }
foreach($ic in $icons){ $mods += ,@($ic.FullName, "/System/Icons/$($ic.Name)") }
$image=$null
$image=New-DiskImage $mods
[IO.File]::WriteAllBytes("$PWD\build\Statky.img",$image)
Write-Host "Statky.img ready ($($payload.Length) bytes in boot payload)"
New-Binary rom @('tools/rom.S') @('-Ttext=0xf0000')
$rom=[byte[]]::new(512KB)
$payload.CopyTo($rom,0)
[IO.File]::ReadAllBytes("$PWD\build\rom.bin").CopyTo($rom,448KB)
[IO.File]::WriteAllBytes("$PWD\build\test.rom",$rom)
if ($TestHang) {
    # Only the test image gets a Pulse that stalls on its first launch.
    $src=[IO.File]::ReadAllText("$PWD\user\taskmgr.c")
    $src.Replace('void app(void){','void app(void){if(call(TIME,0)<300)for(;;)asm volatile("pause");') | Set-Content build/hang.c -Encoding UTF8
    New-PE Hang.exe build/hang.c 0x4000000 app
    $data=[IO.File]::ReadAllBytes("$PWD/build/system/Hang.exe")
    Move-Item build/system/Hang.exe build/Hang.exe -Force
    $mods2=@()
    foreach($m in $mods){ if($m[1] -eq '/System/Apps/Pulse.exe'){ $mods2+=,@("$PWD\build\Hang.exe",$m[1]) } else { $mods2+=,@($m[0],$m[1]) } }
    $image=$null
    $himage=New-DiskImage $mods2
    [IO.File]::WriteAllBytes("$PWD\build\hang-test.img",$himage)
}


if ($TestCrash) {
    # Use separate binaries for the test image only. The first instance of
    # each test process faults after startup. User-confirmed relaunches run normally.
    $testMods=@()
    $targets=@{'Dwm.exe'='dwm';'Desktop.exe'='desktop';'Beacon.exe'='beacon';'Terminal.exe'='terminal'}
    foreach($m in $mods) {
        $leaf=[IO.Path]::GetFileName($m[1])
        if ($targets.ContainsKey($leaf)) {
            $src=[IO.File]::ReadAllText("$PWD/user/$($targets[$leaf]).c")
            $fault='void app(void){if(call(TIME,0)<200){while(call(TIME,0)<200)call(WAIT,0);asm volatile("ud2");}'
            if($leaf -eq 'Terminal.exe'){$fault='void app(void){if(call(TIME,0)<200)asm volatile("ud2");'}
            $src.Replace('void app(void){',$fault) | Set-Content "build/crash-$leaf.c" -Encoding UTF8
            New-PE "crash-$leaf" "build/crash-$leaf.c" 0x4000000 app
            $testMods+=,@("$PWD/build/system/crash-$leaf",$m[1])
        }else{$testMods+=,@($m[0],$m[1])}
    }
    $testImage=New-DiskImage $testMods
    [IO.File]::WriteAllBytes("$PWD/build/crash-test.img",$testImage)
}
