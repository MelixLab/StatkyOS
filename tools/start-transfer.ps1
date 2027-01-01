param(
    [string]$Folder = "",
    [int]$Port = 8765
)
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Folder) {
    $Folder = Read-Host "请把要发送的文件夹或文件拖到这里，然后回车"
}
$Folder = $Folder.Trim().Trim('"')
if (Test-Path -LiteralPath $Folder -PathType Leaf) { $Folder = Split-Path -Parent $Folder }
& python (Join-Path $here "transfer_server.py") $Folder $Port
