param([string]$Bin=$env:STATKY_LLVM,[switch]$RefreshFont,[switch]$TestHang,[switch]$TestCrash,[switch]$Glibc,[switch]$ChromeRuntime,[switch]$QQRuntime)
if($QQRuntime -or $ChromeRuntime -or (Test-Path "$PSScriptRoot/build/glibc/libc.so.6") -or (Test-Path 'D:/Statky-build-archive/build-live/glibc/libc.so.6')){$Glibc=$true}
$diskMiB=if($QQRuntime){768}elseif($ChromeRuntime){160}else{64}
$qqOutDir='E:\Statky-qq-build'
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
if (!$Bin) {
    # Prefer our known-good local LLVM toolchain; NDK clang can crash on this setup.
    $own = Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'tools_llvm\dist\llvm-mingw-20261215-ucrt-x86_64\bin'
    if (Test-Path (Join-Path $own 'clang.exe')) { $Bin = $own }
    if (!$Bin) { $Bin = Get-ChildItem 'D:\Android\Sdk\ndk\*\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe' -ErrorAction Ignore | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty DirectoryName }
    if (!$Bin) { $Bin = Split-Path (Get-Command clang.exe).Source }
}
function Invoke-Compiler($tool, [string[]]$options) {
    & "$Bin\$tool.exe" @options
    if ($LASTEXITCODE) { throw "$tool failed" }
}
New-Item -ItemType Directory build -Force | Out-Null
# Ensure the local CA/TSA trust anchor exists before the kernel compiles the
# embedded public keys. Existing keys/trust_anchor.h are never regenerated.
& python tools/stksign.py ensure
if ($LASTEXITCODE) { throw "Signature trust anchor setup failed" }
if ($RefreshFont -or !(Test-Path build/font.bin) -or (Get-ChildItem user,sdk,kernel,common,tools,docs -Recurse -File -ErrorAction Ignore | Where-Object LastWriteTime -gt (Get-Item build/font.bin).LastWriteTime)) { & ./tools/font.ps1 }
if (!(Test-Path build/font_rescue.bin) -or (Get-Item tools/font_legacy.ps1).LastWriteTime -gt (Get-Item build/font_rescue.bin).LastWriteTime) { & ./tools/font_legacy.ps1 }
if ($RefreshFont -or !(Test-Path build/fontmono.bin) -or (Get-ChildItem user,tools -Recurse -File | Where-Object LastWriteTime -gt (Get-Item build/fontmono.bin).LastWriteTime)) { & ./tools/fontmono.ps1 }
if (!(Test-Path build/fontcjk.bin) -or (Get-Item build/fontcjk.bin).LastWriteTime -lt (Get-Item tools/fontcjk.ps1).LastWriteTime) { & ./tools/fontcjk.ps1 }
$flags = '--target=i386-none-elf','-march=i586','-Os','-ffreestanding','-fno-pic','-fno-stack-protector','-fno-asynchronous-unwind-tables','-mno-sse','-mno-mmx','-mstack-alignment=4','-Wall','-Wextra','-Werror','-c'
function New-Binary($name,$sources,$link,[switch]$Kernel64) {
    $objs = foreach($src in $sources){
        $obj="build/$([IO.Path]::GetFileNameWithoutExtension($src)).o"
        $extra=@()
        if($Kernel64){$extra=@('--target=x86_64-none-elf','-march=x86-64','-mno-mmx','-mno-sse','-mno-red-zone','-fno-pic','-mcmodel=small','-Wno-int-to-pointer-cast','-Wno-pointer-to-int-cast')}
        elseif($src -like 'user/*'){$extra=@('-DUSER')}
        Invoke-Compiler clang ($flags+$extra+@($src,'-o',$obj))
        $obj
    }
    $em=if($Kernel64){'elf_x86_64'}else{'elf_i386'}
    Invoke-Compiler ld.lld (@('-m',$em,'--build-id=none','--image-base=0','-o',"build/$name.elf")+$link+@($objs))
    Invoke-Compiler llvm-objcopy @('-O','binary',"build/$name.elf","build/$name.bin")
}
New-Binary boot @('boot/start.S') @('-Ttext=0x7c00')
function New-StatkyModule($name,$src,$base,$entry) {
    $out="build/system/$name"
    $obj="build/$name.o"
    $extra=@()
    $opt=$flags+@('-Wno-unused-function','-Iuser','-Isdk','-fno-builtin')
    if($entry -eq 'app'){
        if($name -eq 'Browser.stx'){
            # Browser host + WebDeck engine run as native x86-64 ring-3.
            $em='elf_x86_64'; $magic='0x32585453'; $limit='0x3e0000'
            $opt=@('--target=x86_64-none-elf','-march=x86-64','-mno-mmx','-mno-sse','-mno-red-zone',
                '-Os','-ffreestanding','-fno-pic','-fno-stack-protector','-fno-asynchronous-unwind-tables',
                '-mcmodel=small','-Iuser','-fno-builtin','-DUSER','-DSTATKY_LIBC',
                '-Ithird_party/netsurf/shim','-Ithird_party/netsurf/libwapcaplet/include',
                '-Ithird_party/netsurf/libparserutils/include','-Ithird_party/netsurf/hubbub/include',
                '-Ithird_party/netsurf/libcss/include','-Ithird_party/quickjs','-Ithird_party/qjs_shim',
                '-Wno-int-to-pointer-cast','-Wno-pointer-to-int-cast','-Wall','-Wextra','-Werror',
                '-Wno-unused-function','-c')
            New-Item -ItemType Directory build/quickjs -Force | Out-Null
            $qjsSrc=@('quickjs.c','dtoa.c','libregexp.c','libunicode.c','cutils.c')
            $qjsFlags=@('--target=x86_64-none-elf','-march=x86-64','-msse2','-mno-red-zone',
                '-Os','-ffreestanding','-fno-pic','-fno-stack-protector','-fno-asynchronous-unwind-tables',
                '-mcmodel=small','-DUSER','-DSTATKY_LIBC','-DSTATKY_FREESTANDING',
                '-DCONFIG_VERSION="2026-06-04"','-Ithird_party/quickjs','-Ithird_party/qjs_shim',
                '-Ithird_party/netsurf/shim','-w','-c')
            foreach($qf in $qjsSrc){
                $qo="build/quickjs/$($qf -replace '\.c$','.o')"
                $qs="third_party/quickjs/$qf"
                if(!(Test-Path $qo) -or (Get-Item $qs).LastWriteTime -gt (Get-Item $qo).LastWriteTime){
                    Invoke-Compiler clang ($qjsFlags+@($qs,'-o',$qo))
                }
            }
            Invoke-Compiler clang @('--target=x86_64-none-elf','-c','user/iconlib64_only.S','-o','build/iconlib64.o')
            $extra+='build/iconlib64.o'
            $nat=@('--target=x86_64-none-elf','-march=x86-64','-mno-mmx','-mno-sse','-mno-red-zone',
                '-Os','-ffreestanding','-fno-pic','-fno-stack-protector','-fno-asynchronous-unwind-tables',
                '-mcmodel=small','-Ithird_party/netsurf/shim','-w','-c')
            Invoke-Compiler clang ($nat+@('user/netsurf_compat.c','-o','build/netsurf_compat.o'))
            $extra+='build/netsurf_compat.o'
            $qmath=@('--target=x86_64-none-elf','-march=x86-64','-msse2','-mno-red-zone',
                '-Os','-ffreestanding','-fno-pic','-fno-stack-protector','-fno-asynchronous-unwind-tables',
                '-mcmodel=small','-Ithird_party/qjs_shim','-Ithird_party/netsurf/shim','-w','-c')
            Invoke-Compiler clang ($qmath+@('user/qjs_math.c','-o','build/qjs_math.o'))
            $extra+='build/qjs_math.o'
            $extra+=Get-ChildItem 'build/quickjs' -Filter *.o | ForEach-Object { $_.FullName }
            $extra+=Get-ChildItem 'build/netsurf' -Filter *.o | ForEach-Object { $_.FullName }
        }else{
            $em='elf_i386'; $magic='0x31585453'; $limit='0x3e0000'
            $opt+='-DUSER'
            # Fonts come from /System/Fonts (mapped read-only by the kernel);
            # applications only link the icon assets they actually draw.
            if($name -notin 'Beacon.stx','Hello.stx','SkRuntime.stx','SkRawRuntime.stx','SkDesignRuntime.stx','Studio.stx','SkConsole.stx','SkProcess.stx'){
                $extra+='build/icons.o'
            }elseif($name -in 'SkRuntime.stx','SkRawRuntime.stx','SkDesignRuntime.stx','Studio.stx','SkConsole.stx','SkProcess.stx'){
                $extra+='build/sdkrt.o'
            }
        }
    }else{
        $em='elf_x86_64'; $magic='0x31444b53'; $limit='0x40000'
        $opt+=@('--target=x86_64-none-elf','-march=x86-64','-mno-red-zone','-Wno-int-to-pointer-cast','-Wno-pointer-to-int-cast')
    }
    Invoke-Compiler clang ($opt+@($src,'-o',$obj))
    $linkArgs=@('-m',$em,'--build-id=none','-T','user/layout.ld','-e',$entry,
        "--defsym=image_base=$base","--defsym=entry_point=$entry","--defsym=module_magic=$magic",
        "--defsym=image_limit=$limit")
    if($entry -eq 'app'){
        # System font pack mapped by the kernel at FONTMAP (see kernel/core.c).
        $linkArgs+=@('--defsym=font=0xA001000','--defsym=fontcjk=0xA200000','--defsym=fontmono=0xA300000')
    }
    if($name -eq 'Browser.stx'){
        $linkArgs+='--gc-sections'
        $linkArgs+='-o',"build/$name.elf"
        [IO.File]::WriteAllLines((Join-Path $PWD 'build/link_Browser.rsp'),($linkArgs+$obj+$extra))
        Invoke-Compiler ld.lld @('@build/link_Browser.rsp')
    }else{
        Invoke-Compiler ld.lld ($linkArgs+@('-o',"build/$name.elf",$obj)+$extra)
    }
    Invoke-Compiler llvm-objcopy @('-O','binary',"build/$name.elf",$out)
}
New-Item -ItemType Directory build/system -Force | Out-Null
& node tools/icons.js
if ($LASTEXITCODE) {throw "Icon build failed"}
& node tools/iconlib.js
if ($LASTEXITCODE) {throw "Icon library build failed"}
Invoke-Compiler clang @('--target=i386-none-elf','-c','user/iconlib.S','-o','build/icons.o')
Invoke-Compiler clang @('--target=x86_64-none-elf','-c','user/iconlib.S','-o','build/icons64.o')
# Shared native SDK library: one fixed-address image loaded once by the kernel
# and mapped into every process (RO code/rodata + RW data).
Invoke-Compiler clang @('--target=i386-none-elf','-march=i586','-Os','-ffreestanding','-fno-pic','-fno-builtin','-c','sdk/sdkrt.c','-o','build/sdkrt.o')
Invoke-Compiler clang ($flags+@('-Wno-unused-function','-Wno-unused-variable','-Wno-unused-but-set-variable',
    '-Wno-pointer-to-int-cast','-Wno-int-to-pointer-cast','-Iuser','-Isdk','-fno-builtin','-DUSER',
    '-ffunction-sections','-fdata-sections','sdk/statky.c','-o','build/statky.o'))
Invoke-Compiler ld.lld @('-m','elf_i386','--build-id=none','-T','sdk/slib.ld','-e','_start',
    '--defsym=font=0xA001000','--defsym=fontcjk=0xA200000','--defsym=fontmono=0xA300000',
    '-o','build/statky.elf','build/statky.o','build/icons.o')
Invoke-Compiler llvm-objcopy @('-O','binary','build/statky.elf','build/statky.slib')
# System font pack: /System/Fonts/zh-CN.fnt (loaded by the kernel, shared RO).
$lat=[IO.File]::ReadAllBytes("$PWD\build\font.bin")
$cjk=[IO.File]::ReadAllBytes("$PWD\build\fontcjk.bin")
$mono=[IO.File]::ReadAllBytes("$PWD\build\fontmono.bin")
if($lat.Length -gt 0x1FF000){throw 'font.bin exceeds the 2 MiB proportional UI atlas window'}
if($cjk.Length -gt 0x100000){throw 'fontcjk.bin exceeds the 1 MiB CJK fallback atlas window'}
if($mono.Length -gt 0x100000){throw 'fontmono.bin exceeds the 1 MiB monospace atlas window'}
$pack=[byte[]]::new(0x300000+$mono.Length)
$packHdr=@([uint32]0x464B5453,[uint32]1,[uint32]$pack.Length,[uint32]0x1000,[uint32]$lat.Length,[uint32]0x200000,[uint32]$cjk.Length,[uint32]0x300000,[uint32]$mono.Length)
for($i=0;$i -lt $packHdr.Length;$i++){[Array]::Copy([BitConverter]::GetBytes($packHdr[$i]),0,$pack,$i*4,4)}
$packName=[Text.Encoding]::ASCII.GetBytes('HarmonyOS Sans SC')
[Array]::Copy($packName,0,$pack,36,$packName.Length)
[Array]::Copy($lat,0,$pack,0x1000,$lat.Length)
[Array]::Copy($cjk,0,$pack,0x200000,$cjk.Length)
[Array]::Copy($mono,0,$pack,0x300000,$mono.Length)
# User-selectable system font pack: the kernel loads /System/Fonts/HarmonyOS.fnt
# first, with zh-CN.fnt kept as the built-in fallback.
[IO.File]::WriteAllBytes("$PWD\build\font_HarmonyOS.fnt",$pack)
[IO.File]::Copy("$PWD\build\font_HarmonyOS.fnt","$PWD\build\font_zh-CN.fnt",$true)
& node tools/build-winpe.js
if ($LASTEXITCODE) {throw "Win32 test image build failed"}
New-StatkyModule Canvas.skd drivers/display.c 0x300000 DriverEntry
New-StatkyModule Pointer.skd drivers/input.c 0x340000 DriverEntry
New-StatkyModule Net.skd drivers/net.c 0x380000 DriverEntry
New-StatkyModule Beacon.stx user/beacon.c 0x4000000 app
New-StatkyModule Prism.stx user/dwm.c 0x4000000 app
New-StatkyModule Desktop.stx user/desktop.c 0x4000000 app
New-StatkyModule Memo.stx user/notes.c 0x4000000 app
New-StatkyModule Atlas.stx user/files.c 0x4000000 app
New-StatkyModule Pulse.stx user/taskmgr.c 0x4000000 app
New-StatkyModule Settings.stx user/settings.c 0x4000000 app
New-StatkyModule Tools.stx user/tools.c 0x4000000 app
New-StatkyModule Viewer.stx user/viewer.c 0x4000000 app
New-StatkyModule Terminal.stx user/terminal.c 0x4000000 app
New-StatkyModule Bench.stx user/bench.c 0x4000000 app
New-StatkyModule Store.stx user/store.c 0x4000000 app
New-StatkyModule Package.stx user/package.c 0x4000000 app
$qjsPre=[IO.File]::ReadAllText((Join-Path $PWD 'user/qjs_prelude.js'))
$qjsPre=$qjsPre.Replace('\','\\').Replace('"','\"').Replace("`r`n","\n").Replace("`r","\n").Replace("`n","\n")
[IO.File]::WriteAllText((Join-Path $PWD 'build/qjs_prelude.inc'),"static const char qjs_prelude_js[] = `"$qjsPre`";`n",[Text.Encoding]::ASCII)
# Build the embedded NetSurf HTML/CSS libraries for WebDeck.
$nsRoot = Join-Path $PWD 'third_party\netsurf'
$nsOut = Join-Path $PWD 'build\netsurf'
New-Item -ItemType Directory $nsOut -Force | Out-Null
$genExe = Join-Path $PWD 'build\gen_parser.exe'
$genSrc = Join-Path $PWD 'third_party\netsurf\libcss\src\parse\properties\css_property_parser_gen.c'
if (!(Test-Path $genExe) -or (Get-Item $genSrc).LastWriteTime -gt (Get-Item $genExe).LastWriteTime) {
    & "$Bin\clang.exe" @('-O2',$genSrc,'-o',$genExe)
    if ($LASTEXITCODE) { throw 'libcss parser generator build failed' }
}
$autogenDir = Join-Path $PWD 'build\netsurf_autogen'
New-Item -ItemType Directory $autogenDir -Force | Out-Null
$propGen = Join-Path $PWD 'third_party\netsurf\libcss\src\parse\properties\properties.gen'
foreach ($line in Get-Content $propGen) {
    if ($line -match '^([^#][^:]+):') {
        $key = $Matches[1]
        $auto = Join-Path $autogenDir "autogenerated_$key.c"
        if (!(Test-Path $auto) -or (Get-Item $propGen).LastWriteTime -gt (Get-Item $auto).LastWriteTime) {
            & $genExe -o $auto $line
            if ($LASTEXITCODE) { throw "libcss parser generation failed: $key" }
        }
    }
}
$nsBase = @('--target=x86_64-none-elf','-march=x86-64','-mno-mmx','-mno-sse','-mno-red-zone','-Os','-ffreestanding','-fno-pic','-fno-stack-protector','-fno-asynchronous-unwind-tables','-mcmodel=small','-DUSER','-DSTATKY_LIBC','-DSTATKY_FREESTANDING','-DWITHOUT_ICONV_FILTER','-Ithird_party/netsurf/shim','-Ithird_party/netsurf/libwapcaplet/include','-Ithird_party/netsurf/libparserutils/include','-Ithird_party/netsurf/hubbub/include','-Ithird_party/netsurf/libcss/include','-w','-c')
Get-ChildItem $nsRoot -Recurse -Filter *.c | Where-Object { $_.Name -ne 'css_property_parser_gen.c' } | ForEach-Object {
    $rel = $_.FullName.Substring($nsRoot.Length+1)
    $o = Join-Path $nsOut (($rel -replace '[\\/]','_') -replace '\.c$','.o')
    if (!(Test-Path $o) -or $_.LastWriteTime -gt (Get-Item $o).LastWriteTime) {
        $nsInc = switch -Wildcard ($rel) {
            'hubbub*' { @('-Ithird_party/netsurf/hubbub/src','-Ithird_party/netsurf/libparserutils/src') }
            'libcss*' { @('-Ithird_party/netsurf/libcss/src','-Ithird_party/netsurf/libparserutils/src') }
            'libparserutils*' { @('-Ithird_party/netsurf/libparserutils/src') }
            default { @() }
        }
        Invoke-Compiler clang ($nsBase+$nsInc+@($_.FullName,'-o',$o))
    }
}
Get-ChildItem $autogenDir -Filter *.c | ForEach-Object {
    $o = Join-Path $nsOut (($_.BaseName) + '.o')
    if (!(Test-Path $o) -or $_.LastWriteTime -gt (Get-Item $o).LastWriteTime) {
        Invoke-Compiler clang ($nsBase+@('-Ithird_party/netsurf/libcss/src','-Ithird_party/netsurf/libparserutils/src',$_.FullName,'-o',$o))
    }
}
New-StatkyModule Browser.stx user/browser.c 0x4000000 app
New-StatkyModule NetSvc.stx user/netsvc.c 0x4000000 app
New-StatkyModule Hello.stx user/hello.c 0x4000000 app
New-StatkyModule ClickLab.stx user/clicklab.c 0x4000000 app
New-StatkyModule SigView.stx user/sigview.c 0x4000000 app
New-StatkyModule SkRuntime.stx sdk/runtime.c 0x4000000 app
New-StatkyModule SkRawRuntime.stx sdk/runtime_raw.c 0x4000000 app
New-StatkyModule SkDesignRuntime.stx sdk/runtime_design.c 0x4000000 app
New-StatkyModule SkConsole.stx sdk/runtime_console.c 0x4000000 app
New-StatkyModule SkProcess.stx sdk/runtime_process.c 0x4000000 app
New-StatkyModule Studio.stx sdk/studio.c 0x4000000 app
# Native SDK examples: GUI / console / headless built by the host SDK compiler.
& node tools/stkstudio.js build sdk/examples/hello-gui --out build/system/HelloSdk.stx --bin $Bin
if ($LASTEXITCODE) { throw "SDK GUI example build failed" }
& node tools/stkstudio.js build sdk/examples/hello-console --out build/system/ConsoleSdk.stx --bin $Bin
if ($LASTEXITCODE) { throw "SDK console example build failed" }
& node tools/stkstudio.js build sdk/examples/hello-process --out build/system/PlainSdk.stx --bin $Bin
if ($LASTEXITCODE) { throw "SDK process example build failed" }
# Sign every system application with the local Statky CA/TSA. Administrator
# apps declare req_priv=admin (UAC consent on every open); other apps run as
# ordinary user programs. Core kernel services stay pinned SYSTEM.
$sigAdmin = @('Settings.stx','Tools.stx','Viewer.stx','Terminal.stx','Package.stx','Pulse.stx')
$sigUser = @('Prism.stx','Desktop.stx','Memo.stx','Atlas.stx','Beacon.stx',
    'Bench.stx','Store.stx','Browser.stx','NetSvc.stx','Hello.stx','ClickLab.stx','SigView.stx','Studio.stx')
foreach ($sf in $sigAdmin) {
    & python tools/stksign.py sign "build/system/$sf" --priv admin
    if ($LASTEXITCODE) { throw "Signing $sf failed" }
}
foreach ($sf in $sigUser) {
    & python tools/stksign.py sign "build/system/$sf" --priv user
    if ($LASTEXITCODE) { throw "Signing $sf failed" }
}
# Panic/blue-screen font: dedicated antialiased HarmonyOS ASCII atlases,
# compressed to fit the 256 KiB boot payload.
& python "$PWD\tools\font_panic.py" "$PWD\build\emergency.bin" "$PWD\resources\fonts\HarmonyOS_Sans_SC_Regular.ttf" "$PWD\resources\fonts\HarmonyOS_Sans_SC_Medium.ttf"
if ($LASTEXITCODE) { throw "Panic font generation failed" }
$atlas=[IO.File]::ReadAllBytes("$PWD\build\font_rescue.bin")
$offset=4+2*[BitConverter]::ToInt32($atlas,0)
# Only include the 14px glyphs used by the independent recovery dialog.
$glyphs = [IO.File]::ReadAllText("$PWD/user/recovery.h") + '窗口管理器 (Prism.stx)'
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
if ($boot.Length -ne 512 -or $boot[510] -ne 85 -or $boot[511] -ne 170 -or $payload.Length -gt 327680) {throw 'Invalid image layout'}
function New-Volume($offsetSectors,$mods){
    $rel=@($mods | ForEach-Object {
        $p=$_[0]
        if($p.StartsWith($PWD.Path+'\')){$p=$p.Substring($PWD.Path.Length+1)}
        "$p=$($_[1])"
    })
    if($QQRuntime){
        New-Item -ItemType Directory -Force -Path $qqOutDir | Out-Null
        $vol="$qqOutDir\Statky-tmp-vol.img"
        $argFile="$qqOutDir\mkfs-args.json"
        $mkArgs=@($vol, [string]($diskMiB-1), "--mbr=1024") + $rel
        [IO.File]::WriteAllText($argFile, ($mkArgs | ConvertTo-Json -Depth 3), [Text.UTF8Encoding]::new($false))
        & node tools/mkfs-argfile.js $argFile 2>&1 | Out-Host
        if($LASTEXITCODE){throw "mkfs failed"}
        $off=[int64]$offsetSectors*512
        $src=[IO.File]::OpenRead($vol)
        $dst=[IO.File]::Open("$PWD/build/Statky-QQ.img",'Open','ReadWrite')
        try {
            $dst.SetLength([int64]$diskMiB*1MB)
            $src.Position=$off; $dst.Position=$off
            $src.CopyTo($dst,4MB)
            $src.Position=446; $mbr=[byte[]]::new(16); [void]$src.Read($mbr,0,16)
            $dst.Position=446; $dst.Write($mbr,0,16)
        } finally { $src.Close(); $dst.Close() }
        Remove-Item -LiteralPath $vol -Force -ErrorAction SilentlyContinue
    } else {
        $vol="$PWD/build/Statky-tmp-vol.img"
        & node tools/mkfs.js $vol ($diskMiB-1) "--mbr=1024" @rel 2>&1 | Out-Host
        if($LASTEXITCODE){throw "mkfs failed"}
        $bytes=[IO.File]::ReadAllBytes($vol)
        $off=$offsetSectors*512
        [Array]::Copy($bytes,$off,$image,$off,$bytes.Length-$off)
        [Array]::Copy($bytes,446,$image,446,16)
    }
}
function New-DiskImage($mods){
    if($QQRuntime){
        $fs=[IO.File]::Open("$PWD/build/Statky-QQ.img",'Create','ReadWrite')
        try {
            $fs.SetLength([int64]$diskMiB*1MB)
            $fs.Position=0; $fs.Write($boot,0,$boot.Length)
            $fs.Position=512; $fs.Write($payload,0,$payload.Length)
        } finally { $fs.Close() }
        New-Volume 1024 $mods
        $link="$qqOutDir\Statky-QQ.img"
        if(Test-Path -LiteralPath $link){Remove-Item -LiteralPath $link -Force}
        Move-Item -LiteralPath "$PWD/build/Statky-QQ.img" -Destination $link -Force
        return @{QQ=$true;Path=$link}
    }
    $img=[byte[]]::new($diskMiB*1MB)
    $boot.CopyTo($img,0)
    $payload.CopyTo($img,512)
    $script:image=$img
    New-Volume 1024 $mods
    return ,$img
}
$mods=@(
    @("$PWD\build\system\Canvas.skd",'/System/Drivers/Canvas.skd'),
    @("$PWD\build\system\Pointer.skd",'/System/Drivers/Pointer.skd'),
    @("$PWD\build\system\Net.skd",'/System/Drivers/Net.skd'),
    @("$PWD\build\system\Prism.stx",'/System/Apps/Prism.stx'),
    @("$PWD\build\system\Desktop.stx",'/System/Apps/Desktop.stx'),
    @("$PWD\build\system\Memo.stx",'/System/Apps/Memo.stx'),
    @("$PWD\build\system\Pulse.stx",'/System/Apps/Pulse.stx'),
    @("$PWD\build\system\Atlas.stx",'/System/Apps/Atlas.stx'),
    @("$PWD\build\system\Beacon.stx",'/System/Apps/Beacon.stx'),
    @("$PWD\build\system\Settings.stx",'/System/Apps/Settings.stx'),
    @("$PWD\build\system\Tools.stx",'/System/Apps/Tools.stx'),
    @("$PWD\build\system\Viewer.stx",'/System/Apps/Viewer.stx'),
    @("$PWD\build\system\Terminal.stx",'/System/Apps/Terminal.stx'),
    @("$PWD\build\system\Bench.stx",'/System/Apps/Bench.stx'),
    @("$PWD\build\system\Store.stx",'/System/Apps/Store.stx'),
    @("$PWD\build\system\Package.stx",'/System/Apps/Package.stx'),
    @("$PWD\build\system\Browser.stx",'/System/Apps/Browser.stx'),
    @("$PWD\docs\demo.html",'/System/Docs/demo.html'),
    @("$PWD\build\font_HarmonyOS.fnt",'/System/Fonts/HarmonyOS.fnt'),
    @("$PWD\build\font_zh-CN.fnt",'/System/Fonts/zh-CN.fnt'),
    @("$PWD\build\system\NetSvc.stx",'/System/Apps/NetSvc.stx'),
    @("$PWD\build\system\Hello.stx",'/System/Apps/Hello.stx'),
    @("$PWD\build\system\SigView.stx",'/System/Apps/SigView.stx'),
    @("$PWD\build\system\Studio.stx",'/System/Apps/Studio.stx'),
    @("$PWD\build\system\SkRuntime.stx",'/System/SDK/SkRuntime.stx'),
    @("$PWD\build\system\SkRawRuntime.stx",'/System/SDK/SkRawRuntime.stx'),
    @("$PWD\build\system\SkDesignRuntime.stx",'/System/SDK/SkDesignRuntime.stx'),
    @("$PWD\build\system\SkConsole.stx",'/System/SDK/SkConsole.stx'),
    @("$PWD\build\system\SkProcess.stx",'/System/SDK/SkProcess.stx'),
    @("$PWD\build\statky.slib",'/System/Lib/statky.slib'),
    @("$PWD\build\system\HelloSdk.stx",'/System/Apps/HelloSdk.stx'),
    @("$PWD\build\system\ConsoleSdk.stx",'/System/Apps/ConsoleSdk.stx'),
    @("$PWD\build\system\PlainSdk.stx",'/System/Apps/PlainSdk.stx'),
    @("$PWD\user\wallpapers\light.rgb565",'/System/Wallpapers/light.rgb565'),
    @("$PWD\user\wallpapers\dark.rgb565",'/System/Wallpapers/dark.rgb565'),
    @("$PWD\user\wallpapers\light.jpg",'/System/Wallpapers/light.jpg'),
    @("$PWD\user\wallpapers\dark.jpg",'/System/Wallpapers/dark.jpg'),
    @("$PWD\user\wallpapers\README.txt",'/System/Wallpapers/README.txt')
)
# Icon library source files shipped with the system: C:\System\Icons
$icons = Get-ChildItem "$PWD\icon\svg\dark" -Filter *.svg | Where-Object { $_.Name.Length -le 27 }
foreach($ic in $icons){ $mods += ,@($ic.FullName, "/System/Icons/$($ic.Name)") }
# Linux binaries are conventional ET_EXEC images and never use the native linker script.
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fno-pic','-Os','-Wall','-Werror','-c','linux/tools.c','-o','build/linux-tools.o')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-c','linux/start.S','-o','build/linux-start.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-static','--image-base=0x400000','--build-id=none','-o','build/linux-tools.elf','build/linux-start.o','build/linux-tools.o')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fno-pic','-O2','-Wall','-Werror','-c','linux/orbit.c','-o','build/orbit.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-static','--image-base=0x400000','--build-id=none','-o','build/orbit.elf','build/linux-start.o','build/orbit.o')
$mods+=,@("$PWD/build/orbit.elf",'/Linux/bin/orbit.elf')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-c','linux/probe.S','-o','build/probe.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-static','--image-base=0x400000','--build-id=none','-o','build/probe.elf','build/probe.o')
$mods+=,@("$PWD/build/linux-tools.elf",'/Linux/bin/statbox.elf')
$mods+=,@("$PWD/linux/welcome.txt",'/Linux/welcome.txt')
# Dynamically linked test: libstatky.so in /Linux/lib and dynmain.elf in /Linux/bin.
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fPIC','-Os','-Wall','-Werror','-c','linux/libstatky.c','-o','build/libstatky.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-shared','-soname','libstatky.so','--build-id=none','-o','build/libstatky.so','build/libstatky.o')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fno-pic','-Os','-Wall','-Werror','-c','linux/dynmain.c','-o','build/dynmain.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-nostdlib','-no-pie','--image-base=0x400000','--build-id=none','-o','build/dynmain.elf','build/linux-start.o','build/dynmain.o','build/libstatky.so')
$mods+=,@("$PWD/build/dynmain.elf",'/Linux/bin/dynmain.elf')
$mods+=,@("$PWD/build/libstatky.so",'/Linux/lib/libstatky.so')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fPIE','-Os','-Wall','-Werror','-c','linux/sparse.c','-o','build/sparse.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-pie','--no-dynamic-linker','--build-id=none','-o','build/sparse.elf','build/linux-start.o','build/sparse.o')
$mods+=,@("$PWD/build/sparse.elf",'/Linux/bin/sparse.elf')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-c','linux/interp.S','-o','build/interp.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-shared','-e','_start','--build-id=none','-o','build/ld-probe.so','build/interp.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-pie','--dynamic-linker=/lib/ld-probe.so','--build-id=none','-o','build/handoff.elf','build/linux-start.o','build/sparse.o')
$mods+=,@("$PWD/build/ld-probe.so",'/Linux/lib/ld-probe.so')
$mods+=,@("$PWD/build/handoff.elf",'/Linux/bin/handoff.elf')

# Windows mouse pointer themes: every .cur/.ani in the sample pack ships as a
# normal theme folder under /System/Cursors so Settings/Prism can load it.
$cursorPack = Join-Path $PSScriptRoot 'cursor_src\鼠标指针'
if (!(Test-Path -LiteralPath $cursorPack)) { $cursorPack = Join-Path (Split-Path $PSScriptRoot -Parent) 'cursor_src\鼠标指针' }
if (Test-Path -LiteralPath $cursorPack) {
    # Ship the full Windows 17-role pointer set; Settings/Prism maps every role.
    foreach ($cf in Get-ChildItem -LiteralPath $cursorPack -File | Where-Object { $_.Extension -match '^\.(ani|cur)$' }) {
        $mods += ,@($cf.FullName, "/System/Cursors/PandaTomato/$($cf.Name)")
    }
    $cursorInf = Join-Path $cursorPack 'here\右键安装.inf'
    if (Test-Path -LiteralPath $cursorInf) {
        $mods += ,@($cursorInf, '/System/Cursors/PandaTomato/右键安装.inf')
    }
}
$mods += ,@("$PSScriptRoot\isobuild\cursor_config.txt", '/CursorConfig.txt')
# Host addresses for the VM file transfer tool. VMware NAT's 10.0.2.2 host
# loopback is broken on some builds, so Tools also tries the build machine's
# LAN addresses listed here (the host server binds 0.0.0.0:8765).
try {
    $tip = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Ignore | Where-Object {
        $_.IPAddress -notmatch '^(127\.|169\.254\.)' -and $_.InterfaceAlias -notmatch 'VMware|Loopback|Bluetooth|蓝牙'
    } | Select-Object -ExpandProperty IPAddress -Unique
    if ($tip) {
        [IO.File]::WriteAllText("$PWD\build\transfer_host.txt", (($tip -join "`n") + "`n"), [Text.Encoding]::ASCII)
        $mods += ,@("$PWD\build\transfer_host.txt", '/TransferHost.txt')
    }
} catch {}
# PIE with a transitive shared-library dependency and a large zero-fill segment.
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fPIC','-Os','-Wall','-Werror','-c','linux/bridge.c','-o','build/bridge.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-shared','-soname','libbridge.so','--build-id=none','-o','build/libbridge.so','build/bridge.o','build/libstatky.so')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fPIE','-Os','-Wall','-Werror','-c','linux/large.c','-o','build/large.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-pie','--build-id=none','-o','build/large.elf','build/linux-start.o','build/large.o','build/libbridge.so')
$mods+=,@("$PWD/build/large.elf",'/Linux/bin/large.elf')
$mods+=,@("$PWD/build/libbridge.so",'/Linux/lib/libbridge.so')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fno-pic','-O2','-Wall','-Werror','-c','linux/complex.c','-o','build/complex.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-static','--image-base=0x400000','--build-id=none','-o','build/complex.elf','build/linux-start.o','build/complex.o')
$mods+=,@("$PWD/build/complex.elf",'/Linux/bin/complex.elf')
# Threads and futex ABI test (clone + blocking wait queues).
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fno-pic','-Os','-Wall','-Werror','-c','linux/futex.c','-o','build/futex.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-static','--image-base=0x400000','--build-id=none','-o','build/futex.elf','build/linux-start.o','build/futex.o')
$mods+=,@("$PWD/build/futex.elf",'/Linux/bin/futex.elf')
Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fno-pic','-Os','-Wall','-Werror','-c','linux/identity.c','-o','build/identity.o')
Invoke-Compiler ld.lld @('-m','elf_x86_64','-static','--image-base=0x400000','--build-id=none','-o','build/identity.elf','build/linux-start.o','build/identity.o')
$mods+=,@("$PWD/build/identity.elf",'/Linux/bin/identity.elf')
function Find-LinuxDeps([string]$folder){
    $local="$PWD/build/$folder"
    if(Test-Path -LiteralPath $local){return $local}
    $archive="D:/Statky-build-archive/build-live/$folder"
    if(Test-Path -LiteralPath $archive){return $archive}
    throw "Missing Linux dependencies in $local"
}
$glibcDir=$null
if($Glibc){ $glibcDir=Find-LinuxDeps 'glibc' }
elseif((Test-Path -LiteralPath "$PWD/build/glibc") -or (Test-Path -LiteralPath 'D:/Statky-build-archive/build-live/glibc')) {
    # The store installs dynamically linked amd64 console programs; include the
    # base glibc runtime by default whenever the vetted archive is available so
    # those packages can actually launch from the normal image.
    $glibcDir=Find-LinuxDeps 'glibc'
}
if($glibcDir){
    $mods+=,@("$glibcDir/ld-linux-x86-64.so.2",'/Linux/lib64/ld-linux-x86-64.so.2')
    $mods+=,@("$glibcDir/hello.elf",'/Linux/bin/hello.elf')
    $mods+=,@("$glibcDir/hello.elf",'/Catalog/hello.elf')
    foreach($lib in 'libc.so.6','libm.so.6','libpthread.so.0','libdl.so.2','librt.so.1','libresolv.so.2'){
        $mods+=,@("$glibcDir/$lib","/Linux/lib/x86_64-linux-gnu/$lib")
    }
    foreach($doc in 'libc6-copyright','hello-copyright'){
        $mods+=,@("$glibcDir/$doc","/Linux/share/doc/$doc")
    }
}
if($ChromeRuntime){
    $libDir=Find-LinuxDeps 'chrome-libs'
    $mods+=,@("$PWD/linux/fonts.conf",'/Linux/etc/fonts/fonts.conf')
    # Local test fonts stay outside source control.
    if($env:STATKY_LINUX_FONT){
        $font=(Get-Item -LiteralPath $env:STATKY_LINUX_FONT -ErrorAction Stop).FullName
        $mods+=,@($font,'/Linux/usr/share/fonts/Statky.ttf')
    }elseif(Test-Path -LiteralPath "$PWD/build/ChromeStable/fonts"){
        foreach($font in (Get-ChildItem -LiteralPath "$PWD/build/ChromeStable/fonts" -File -Filter '*.ttf')){
            $mods+=,@($font.FullName,"/Linux/usr/share/fonts/$($font.Name)")
        }
    }
    Invoke-Compiler clang @('--target=x86_64-linux-gnu','-ffreestanding','-fno-stack-protector','-fPIE','-Os','-Wall','-Werror','-c','linux/xpaint.c','-o','build/xpaint.o')
    Invoke-Compiler ld.lld @('-m','elf_x86_64','-pie','--dynamic-linker=/lib64/ld-linux-x86-64.so.2','--build-id=none','-o','build/xpaint.elf','build/linux-start.o','build/xpaint.o',"$libDir/libxcb.so.1","$glibcDir/libc.so.6")
    $mods+=,@("$PWD/build/xpaint.elf",'/Linux/bin/xpaint.elf')
    $mods+=,@("$PWD/build/xpaint.elf",'/Catalog/xpaint.elf')
    foreach($lib in (Get-Content -LiteralPath "$libDir/libraries.txt")){
        if($lib -notmatch '^[a-zA-Z0-9_+.-]+[.]so([.][a-zA-Z0-9_.-]+)?$'){throw 'Invalid shared library name'}
        $mods+=,@("$libDir/$lib","/Linux/lib/x86_64-linux-gnu/$lib")
    }
    $mods+=,@("$libDir/notices.txt","/Linux/share/doc/chrome-libs.txt")
    $rtRoot=if($env:STATKY_CHROME_DIR){Join-Path $env:STATKY_CHROME_DIR 'rt'}elseif(Test-Path 'D:\Statky-build-archive\rt'){'D:\Statky-build-archive\rt'}else{"$PWD\build\ChromeStable\rt"}
    $handler="$PWD/build/ChromeStable/chrome_crashpad_handler"
    if((Test-Path -LiteralPath $handler) -and !(Test-Path -LiteralPath "$rtRoot/chrome_crashpad_handler")){
        $mods+=,@($handler,'/Linux/chrome_crashpad_handler')
    }
    foreach($rt in (Get-ChildItem -LiteralPath $rtRoot -Recurse -File)){
        $rel=$rt.FullName.Substring($rtRoot.Length).Replace('\','/')
        $mods+=,@($rt.FullName,"/Linux$rel")
    }
}
if($QQRuntime){
    $mods+=,@("$PWD/linux/fonts.conf",'/Linux/etc/fonts/fonts.conf')
    $mods+=,@("$PWD/resources/fonts/HarmonyOS_Sans_SC_Regular.ttf",'/Linux/usr/share/fonts/HarmonyOS_Sans_SC_Regular.ttf')
    $seen=@{}
    $libDir=Find-LinuxDeps 'chrome-libs'
    foreach($lib in (Get-Content -LiteralPath "$libDir/libraries.txt")){
        if($lib -notmatch '^[a-zA-Z0-9_+.-]+[.]so([.][a-zA-Z0-9_.-]+)?$'){throw 'Invalid shared library name'}
        $dest="/Linux/lib/x86_64-linux-gnu/$lib"
        $mods+=,@("$libDir/$lib",$dest); $seen[$dest]=1
    }
    $extra='D:\Statky-build-archive\qq\extra-libs'
    foreach($f in (Get-ChildItem -LiteralPath $extra -File -Filter '*.so*' -ErrorAction Stop)){
        $dest="/Linux/lib/x86_64-linux-gnu/$($f.Name)"
        if(!$seen.ContainsKey($dest)){$mods+=,@($f.FullName,$dest); $seen[$dest]=1}
    }
    $qqRoot='D:\Statky-build-archive\qq\root\opt\QQ'
    foreach($f in (Get-ChildItem -LiteralPath $qqRoot -Recurse -File)){
        $rel=$f.FullName.Substring($qqRoot.Length).Replace('\','/')
        $mods+=,@($f.FullName,"/Linux/opt/QQ$rel")
    }
}
$image=$null
$image=New-DiskImage $mods
if($QQRuntime){
    Write-Host "Statky-QQ.img ready at $($image.Path) ($($payload.Length) bytes in boot payload)"
} else {
    $imageName=if($ChromeRuntime){'Statky-Chrome.img'}else{'Statky.img'}
    [IO.File]::WriteAllBytes("$PWD/build/$imageName",$image)
    Write-Host "$imageName ready ($($payload.Length) bytes in boot payload)"
}
New-Binary rom @('tools/rom.S') @('-Ttext=0xf0000')
$rom=[byte[]]::new(512KB)
$payload.CopyTo($rom,0)
[IO.File]::ReadAllBytes("$PWD\build\rom.bin").CopyTo($rom,448KB)
[IO.File]::WriteAllBytes("$PWD\build\test.rom",$rom)
if ($TestHang) {
    # Only the test image gets a Pulse that stalls on its first launch.
    $src=[IO.File]::ReadAllText("$PWD\user\taskmgr.c")
    $src.Replace('void app(void){','void app(void){if(call(TIME,0)<300)for(;;)asm volatile("pause");') | Set-Content build/hang.c -Encoding UTF8
    New-StatkyModule Hang.stx build/hang.c 0x4000000 app
    $data=[IO.File]::ReadAllBytes("$PWD/build/system/Hang.stx")
    Move-Item build/system/Hang.stx build/Hang.stx -Force
    $mods2=@()
    foreach($m in $mods){ if($m[1] -eq '/System/Apps/Pulse.stx'){ $mods2+=,@("$PWD\build\Hang.stx",$m[1]) } else { $mods2+=,@($m[0],$m[1]) } }
    $image=$null
    $himage=New-DiskImage $mods2
    [IO.File]::WriteAllBytes("$PWD\build\hang-test.img",$himage)
}


if ($TestCrash) {
    # Use separate binaries for the test image only. The first instance of
    # each test process faults after startup. User-confirmed relaunches run normally.
    $testMods=@()
    $targets=@{'Prism.stx'='dwm';'Desktop.stx'='desktop';'Beacon.stx'='beacon';'Terminal.stx'='terminal'}
    foreach($m in $mods) {
        $leaf=[IO.Path]::GetFileName($m[1])
        if ($targets.ContainsKey($leaf)) {
            $src=[IO.File]::ReadAllText("$PWD/user/$($targets[$leaf]).c")
            $fault='void app(void){if(call(TIME,0)<200){while(call(TIME,0)<200)call(WAIT,0);asm volatile("ud2");}'
            if($leaf -eq 'Terminal.stx'){$fault='void app(void){if(call(TIME,0)<200)asm volatile("ud2");'}
            $src.Replace('void app(void){',$fault) | Set-Content "build/crash-$leaf.c" -Encoding UTF8
            New-StatkyModule "crash-$leaf" "build/crash-$leaf.c" 0x4000000 app
            $testMods+=,@("$PWD/build/system/crash-$leaf",$m[1])
        }else{$testMods+=,@($m[0],$m[1])}
    }
    $testImage=New-DiskImage $testMods
    [IO.File]::WriteAllBytes("$PWD/build/crash-test.img",$testImage)
}
