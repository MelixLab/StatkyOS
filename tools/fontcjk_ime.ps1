Add-Type -AssemblyName System.Drawing
$chars=[Collections.Generic.SortedSet[int]]::new()
$src=[IO.File]::ReadAllText((Join-Path $PWD 'user/pinyin_data.h'))
$body=$src.Substring($src.IndexOf('{')+1)
$hex=[regex]::Matches($body,'0x([0-9a-fA-F]{2})')
$b=New-Object byte[] $hex.Count
for($i=0;$i -lt $hex.Count;$i++){ $b[$i]=[Convert]::ToByte($hex[$i].Groups[1].Value,16) }
$n=[int]$b[0] -bor ([int]$b[1] -shl 8)
$p=2
for($i=0;$i -lt $n;$i++){
    $pl=$b[$p]; $p+=1+$pl
    $nc=[int]$b[$p] -bor ([int]$b[$p+1] -shl 8); $p+=2
    for($k=0;$k -lt $nc;$k++){
        $cp=[int]$b[$p+2*$k] -bor ([int]$b[$p+2*$k+1] -shl 8)
        [void]$chars.Add($cp)
    }
    $p+=2*$nc
}
$ts=[IO.File]::ReadAllText((Join-Path $PWD 'user/terminal.c'))
$ts=[regex]::Replace($ts,'(?s)/\*.*?\*/','')
$ts=[regex]::Replace($ts,'(?m)//.*$','')
foreach($c in $ts.ToCharArray()){if([int]$c -ge 128){[void]$chars.Add([int]$c)}}
foreach($r in @(@(0x2000,0x206F),@(0x3000,0x303F),@(0xFF01,0xFF5E),@(0xFFE0,0xFFE5))){
    for($cp=$r[0];$cp -le $r[1];$cp++){[void]$chars.Add($cp)}
}
$glyphSize=16
$stream=[IO.File]::Create("$PWD\build\fontcjk_ime.bin")
$writer=[IO.BinaryWriter]::new($stream)
$writer.Write([int]$chars.Count)
foreach($c in $chars){$writer.Write([uint16]$c)}
$bmp=[Drawing.Bitmap]::new($glyphSize,$glyphSize,[Drawing.Imaging.PixelFormat]::Format24bppRgb)
$g=[Drawing.Graphics]::FromImage($bmp)
$g.TextRenderingHint='AntiAliasGridFit'
$g.PixelOffsetMode='HighQuality'
$font=[Drawing.Font]::new('Microsoft YaHei',16,[Drawing.FontStyle]::Regular,[Drawing.GraphicsUnit]::Pixel)
if($font.Name -notmatch 'YaHei|雅黑'){throw 'Microsoft YaHei is required'}
$fmt=[Drawing.StringFormat]::new([Drawing.StringFormat]::GenericTypographic)
foreach($code in $chars){
  $g.Clear([Drawing.Color]::Black)
  $s=[string][char]$code
  $g.DrawString($s,$font,[Drawing.Brushes]::White,0,-1,$fmt)
  $writer.Write([byte]0)
  for($y=0;$y -lt $glyphSize;$y++){
    for($x=0;$x -lt $glyphSize;$x+=2){
      $a0=[int]([Math]::Round($bmp.GetPixel($x,$y).R*15/255))
      $a1=[int]([Math]::Round($bmp.GetPixel(($x+1),$y).R*15/255))
      $writer.Write([byte](($a0 -shl 4) -bor $a1))
    }
  }
}
$writer.Dispose();$font.Dispose();$g.Dispose();$bmp.Dispose()
Write-Host "$($chars.Count) CJK glyphs (16px grayscale IME)"

