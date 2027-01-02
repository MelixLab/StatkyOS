Add-Type -AssemblyName System.Drawing
$chars=[Collections.Generic.SortedSet[int]]::new()
32..126 | ForEach-Object { [void]$chars.Add($_) }
Get-ChildItem user -Include '*.c','*.h' -Recurse | ForEach-Object {
    foreach($c in ([IO.File]::ReadAllText($_.FullName)).ToCharArray()) {
        if([int]$c -ge 128){[void]$chars.Add([int]$c)}
    }
}
$stream=[IO.File]::Create("$PWD\build\fontmono.bin")
$writer=[IO.BinaryWriter]::new($stream)
$writer.Write([int]$chars.Count)
foreach($c in $chars){$writer.Write([uint16]$c)}
$w=18; $h=22
$bmp=[Drawing.Bitmap]::new($w,$h)
$g=[Drawing.Graphics]::FromImage($bmp)
$g.TextRenderingHint='AntiAlias'
$fmt=[Drawing.StringFormat]::GenericTypographic
$fmt.FormatFlags=$fmt.FormatFlags -bor [Drawing.StringFormatFlags]::MeasureTrailingSpaces
$asciiFont=[Drawing.Font]::new('Consolas',16,[Drawing.FontStyle]::Regular,[Drawing.GraphicsUnit]::Pixel)
if($asciiFont.Name -ne 'Consolas'){throw 'Consolas is required'}
$pfc=[Drawing.Text.PrivateFontCollection]::new()
$pfc.AddFontFile((Resolve-Path "$PWD\resources\fonts\HarmonyOS_Sans_SC_Regular.ttf").Path)
$cjkFont=[Drawing.Font]::new($pfc.Families[0],16,[Drawing.FontStyle]::Regular,[Drawing.GraphicsUnit]::Pixel)
foreach($code in $chars){
    $g.Clear([Drawing.Color]::Black)
    $s=[string][char]$code
    if($code -lt 128){ $g.DrawString($s,$asciiFont,[Drawing.Brushes]::White,1,-1,$fmt) }
    else { $g.DrawString($s,$cjkFont,[Drawing.Brushes]::White,2,-2,$fmt) }
    $writer.Write([byte](10))
    for($y=0;$y -lt $h;$y++){
        for($x=0;$x -lt $w;$x+=2){
            $writer.Write([byte](($bmp.GetPixel($x,$y).R -band 240) -bor ($bmp.GetPixel(($x+1),$y).R -shr 4)))
        }
    }
}
$writer.Dispose(); $asciiFont.Dispose(); $cjkFont.Dispose(); $pfc.Dispose(); $g.Dispose(); $bmp.Dispose()
Write-Host "$($chars.Count) glyphs, Consolas ASCII + HarmonyOS Sans SC CJK mono atlas"
