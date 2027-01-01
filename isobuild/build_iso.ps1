# 构建 Statky OS 0.6 (x86-64) 可引导 ISO（El Torito 无模拟，适用于 VMware / QEMU）
# 输入: build/kernel.bin、build/vol.img、isobuild/boot.asm
# 输出: build/Statky-0.6-x64.iso
# BOOT.IMG = [2KB 引导代码][内核，截至块 128][0 填充到 0x80000][磁盘 0 镜像 vol.img]
param([string]$Out = '')
$ErrorActionPreference = 'Stop'
$root  = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$build = Join-Path $root 'build'
if (!$Out) { $Out = Join-Path $build 'Statky-0.6-x64.iso' }
$Out = [IO.Path]::GetFullPath($Out)
$Nasm = if (Test-Path 'D:/mingw64/bin/nasm.exe') { 'D:/mingw64/bin/nasm.exe' } else { (Get-Command nasm).Source }
$Mkiso = if (Test-Path 'D:/vm/mkisofs.exe') { 'D:/vm/mkisofs.exe' } else { (Get-Command mkisofs).Source }
$PayloadOffset = 256 * 2048   # 0x80000

function Find-Pattern([byte[]]$buf, [byte[]]$pat, [int]$start = 0) {
    $hits = New-Object System.Collections.Generic.List[int]
    $last = $buf.Length - $pat.Length
    for ($i = $start; $i -le $last; $i++) {
        if ($buf[$i] -ne $pat[0]) { continue }
        $ok = $true
        for ($k = 1; $k -lt $pat.Length; $k++) { if ($buf[$i + $k] -ne $pat[$k]) { $ok = $false; break } }
        if ($ok) { $hits.Add($i) }
    }
    return $hits
}

# 1) 汇编 2KB 引导代码
$bootBin = Join-Path $build 'boot-iso.bin'
& $Nasm -f bin (Join-Path $PSScriptRoot 'boot.asm') -o $bootBin -l (Join-Path $build 'boot-iso.lst')
if ($LASTEXITCODE) { throw 'nasm failed' }
$boot = [IO.File]::ReadAllBytes($bootBin)
if ($boot.Length -ne 2048 -or $boot[510] -ne 0x55 -or $boot[511] -ne 0xAA) { throw 'boot image bad size/signature' }

# 2) 内核与磁盘 0 镜像
$kernel  = [IO.File]::ReadAllBytes((Join-Path $build 'kernel.bin'))
$payload = [IO.File]::ReadAllBytes((Join-Path $build 'vol.img'))
if ($kernel.Length -gt ($PayloadOffset - 2048)) { throw "kernel too large: $($kernel.Length)" }
if ($payload.Length -gt 64MB) { throw 'payload exceeds the 64 MiB ISO window' }
$imgSize = $PayloadOffset + $payload.Length
if ($imgSize % 2048) { throw 'BOOT.IMG must be a multiple of 2048' }
$totalBlocks = [int]($imgSize / 2048)
if ($totalBlocks -gt 65535) { throw 'total_blocks overflow' }
$blkHits = Find-Pattern $boot ([byte[]](0x57, 0x7E))
if ($blkHits.Count -ne 1) { throw "total_blocks marker count: $($blkHits.Count)" }
$blkPos = $blkHits[0]
$boot[$blkPos]   = [byte]($totalBlocks -band 0xFF)
$boot[$blkPos+1] = [byte](($totalBlocks -shr 8) -band 0xFF)

# 3) 生成 stage\BOOT.IMG = [0x80000 零区] + 补丁后的 vol.img
#    做法：先写 512KB 零前缀，再用系统 copy /b 拼接 vol.img（本机 node/FileStream 追加写大缓冲会被落零，
#    而 copy /b 与 Copy-Item 走系统路径可靠），最后把内核与引导代码回写进前 512KB。
$stage = Join-Path $build 'iso_stage'
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory $stage | Out-Null
$stageImg = Join-Path $stage 'BOOT.IMG'
$zeroPrefix = Join-Path $stage 'zero.bin'
[IO.File]::WriteAllBytes($zeroPrefix, (New-Object byte[] $PayloadOffset))
cmd /c copy /b /y "$zeroPrefix" + "$(Join-Path $build 'vol.img')" "$stageImg" | Out-Null
if ($LASTEXITCODE) { throw 'copy /b failed' }
Remove-Item $zeroPrefix -Force
if ((Get-Item $stageImg).Length -ne $imgSize) { throw 'BOOT.IMG size mismatch' }
$fs = $null
for ($try = 0; $try -lt 20 -and -not $fs; $try++) {
    try { $fs = [IO.File]::Open($stageImg, 'Open', 'ReadWrite') }
    catch { Start-Sleep -Milliseconds 250 }
}
if (-not $fs) { throw 'BOOT.IMG is still locked by another process' }
try {
    $fs.Position = 0;          $fs.Write($boot, 0, $boot.Length); $fs.Flush()
    $fs.Position = 2048;       $fs.Write($kernel, 0, $kernel.Length); $fs.Flush()
} finally { $fs.Close() }
# 校验 stage：内核、内核后零缝隙、载荷超级块
$chkStage = [IO.File]::ReadAllBytes($stageImg)
if ($chkStage.Length -ne $imgSize) { throw 'BOOT.IMG size mismatch after patch' }
if ([Text.Encoding]::ASCII.GetString($chkStage, $PayloadOffset + 0x80000 + 3, 8) -ne 'EXFAT   ') { throw 'stage payload missing' }
for ($i = 2048 + $kernel.Length; $i -lt $PayloadOffset; $i++) { if ($chkStage[$i] -ne 0) { throw "stage pad not zero at $i" } }

# 4) mkisofs
if (Test-Path $Out) { Remove-Item $Out -Force }
& $Mkiso -quiet -o $Out -V STATKY06 -b BOOT.IMG -c BOOT.CAT -no-emul-boot -boot-load-size 4 -boot-load-seg 0x7c0 -iso-level 3 $stage
if ($LASTEXITCODE) { throw 'mkisofs failed' }

# 5) 回填 BOOT.IMG 在 ISO 中的 CD 块号
$iso = [IO.File]::ReadAllBytes($Out)
$pvd = 16 * 2048
if ([Text.Encoding]::ASCII.GetString($iso, $pvd + 1, 5) -ne 'CD001') { throw 'ISO PVD missing' }
$rootLba = [BitConverter]::ToUInt32($iso, $pvd + 156 + 2)
$rootLen = [BitConverter]::ToUInt32($iso, $pvd + 156 + 10)
$extent = -1; $fileLen = 0
$off = 0
while ($off -lt $rootLen) {
    $p = [int]($rootLba * 2048 + $off)
    $recLen = $iso[$p]
    if ($recLen -eq 0) { $off = ($off + 2048) -band (-bnot 2047); continue }
    $nameLen = $iso[$p + 32]
    $name = [Text.Encoding]::ASCII.GetString($iso, $p + 33, $nameLen)
    if ($name -eq 'BOOT.IMG;1' -or $name -eq 'BOOT.IMG') {
        $extent = [BitConverter]::ToUInt32($iso, $p + 2)
        $fileLen = [BitConverter]::ToUInt32($iso, $p + 10)
        break
    }
    $off += $recLen
}
if ($extent -le 0) { throw 'BOOT.IMG not found in ISO root' }
if ($fileLen -ne $imgSize) { throw "BOOT.IMG length mismatch: $fileLen vs $imgSize" }
$lbaHits = @(Find-Pattern $iso ([byte[]](0xC9, 0xB3, 0xA7, 0x51)) | Where-Object { $_ -ge ($extent * 2048) -and $_ -lt ($extent * 2048 + 2048) })
if ($lbaHits.Count -ne 1) { throw "img_lba marker count: $($lbaHits.Count)" }
$lbaPos = $lbaHits[0]
$iso[$lbaPos]   = [byte]($extent -band 0xFF)
$iso[$lbaPos+1] = [byte](($extent -shr 8) -band 0xFF)
$iso[$lbaPos+2] = [byte](($extent -shr 16) -band 0xFF)
$iso[$lbaPos+3] = [byte](($extent -shr 24) -band 0xFF)
$fw = [IO.File]::Open($Out, 'Open', 'ReadWrite')
try { $fw.Position = $lbaPos; $fw.Write($iso, $lbaPos, 4) } finally { $fw.Close() }

# 6) 校验
$chk = [IO.File]::ReadAllBytes($Out)
$got = [BitConverter]::ToUInt32($chk, $lbaPos)
if ($got -ne $extent) { throw "img_lba backfill mismatch: $got vs $extent" }
$sig = [Text.Encoding]::ASCII.GetString($chk, [int]($extent * 2048 + $PayloadOffset + 0x80000 + 3), 8)
if ($sig -ne 'EXFAT   ') { throw "ISO payload check failed: '$sig'" }
$desc = [Text.Encoding]::ASCII.GetString($chk, 17 * 2048 + 7, 23)
$catLba = [BitConverter]::ToUInt32($chk, 17 * 2048 + 71)
$defOff = [int]($catLba * 2048 + 32)
Write-Host ("ISO: {0}  {1:N2} MiB  {2} bytes" -f $Out, ($chk.Length / 1MB), $chk.Length)
Write-Host ("BOOT.IMG: CD LBA {0}  blocks {1}  payload sectors {2}  total_blocks_marker@0x{3:X}" -f $extent, $totalBlocks, (($totalBlocks - 256) * 4), $blkPos)
Write-Host ("El Torito: '{0}' catalog LBA {1}  bootable={2} media={3} seg=0x{4:X} count={5} rba={6}" -f `
    $desc.Trim(), $catLba, ($chk[$defOff] -eq 0x88), $chk[$defOff+1], [BitConverter]::ToUInt16($chk, $defOff+2), [BitConverter]::ToUInt16($chk, $defOff+6), [BitConverter]::ToUInt32($chk, $defOff+8))