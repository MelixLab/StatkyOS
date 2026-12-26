# Export an independent VMware machine. Existing disks are never overwritten.
param([string]$Name='Statky-Native',[switch]$Samples,[switch]$StorageDemo)
$ErrorActionPreference='Stop'
Set-Location (Split-Path -Parent $PSScriptRoot)
if ($Name -notmatch '^[A-Za-z0-9_-]+$') { throw 'Invalid machine name' }
$img=Get-Item -LiteralPath 'build/Statky.img'
if ($img.Length % 512) { throw 'Image size must be sector aligned' }
$dir=Join-Path $img.Directory.FullName $Name
if(Test-Path -LiteralPath $dir){throw 'Output directory already exists. Use -Name to choose a new one.'}
New-Item -ItemType Directory -Path $dir | Out-Null
function New-DiskDescriptor([string]$DiskName){
    $flat=Get-Item -LiteralPath "$dir/$DiskName-flat.vmdk"
    $sectors=[long]($flat.Length/512)
    $cylinders=[Math]::Floor($sectors/(16*63))
    $cid=[guid]::NewGuid().ToString('N').Substring(0,8)
@"
# Disk DescriptorFile
version=1
CID=$cid
parentCID=ffffffff
createType="monolithicFlat"
RW $sectors FLAT "$DiskName-flat.vmdk" 0
ddb.adapterType = "ide"
ddb.geometry.cylinders = "$cylinders"
ddb.geometry.heads = "16"
ddb.geometry.sectors = "63"
"@ | Set-Content -Encoding ascii -LiteralPath "$dir/$DiskName.vmdk"
 }
Copy-Item -LiteralPath $img.FullName -Destination "$dir/Statky-flat.vmdk"
New-DiskDescriptor Statky
$second=''
if($Samples){
    & node tools/mkfs.js "$dir/Home-flat.vmdk" 15 --mbr=2048 'build/system/ClickLab.stx=/ClickLab.stx' 'build/probe.elf=/probe.elf' 'build/linux-tools.elf=/statbox.elf' 'linux/samples.txt=/Readme.txt'
    if($LASTEXITCODE){throw 'Sample volume build failed'}
    New-DiskDescriptor Home
    $second='ide0:1.present = "TRUE"' + [Environment]::NewLine + 'ide0:1.fileName = "Home.vmdk"'
}
if($StorageDemo){
    $manager=Join-Path ${env:ProgramFiles(x86)} 'VMware/VMware Workstation/vmware-vdiskmanager.exe'
    foreach($gb in 4,6){
        $slot=if($gb -eq 4){0}else{1}
        & $manager -c -s "${gb}GB" -a ide -t 0 "$dir/Data$gb.vmdk"
        if($LASTEXITCODE){throw 'Sparse disk creation failed'}
        $second+=[Environment]::NewLine + "ide1:$slot.present = `"TRUE`"" + [Environment]::NewLine + "ide1:$slot.fileName = `"Data$gb.vmdk`""
    }
}
@"
.encoding = "UTF-8"
config.version = "8"
virtualHW.version = "16"
displayName = "$Name"
guestOS = "other-64"
firmware = "bios"
memsize = "512"
numvcpus = "1"
ide0:0.present = "TRUE"
ide0:0.fileName = "Statky.vmdk"
$second
serial0.present = "TRUE"
serial0.fileType = "file"
serial0.fileName = "vmserial.log"
floppy0.present = "FALSE"
ethernet0.present = "FALSE"
sound.present = "FALSE"
usb.present = "FALSE"
mks.enable3d = "FALSE"
"@ | Set-Content -Encoding ascii -LiteralPath "$dir/$Name.vmx"
Write-Host "$dir/$Name.vmx"
