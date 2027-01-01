Add-Type -AssemblyName System.Drawing
$chars=[Collections.Generic.SortedSet[int]]::new()
32..126 | ForEach-Object { [void]$chars.Add($_) }
# UI chrome font covers ASCII only; CJK glyphs come from fontcjk at draw time.

Write-Host "Browser UI glyphs: $($chars.Count)"
$stream=[IO.File]::Create("$PWD\build\font_browser.bin")
$writer=[IO.BinaryWriter]::new($stream)
$writer.Write([int]$chars.Count)
foreach($c in $chars){$writer.Write([uint16]$c)}
foreach ($size in 14,16,22,30) {
    $w=$size+4
    $h=$size+8
    $bmp=[Drawing.Bitmap]::new($w,$h)
    $g=[Drawing.Graphics]::FromImage($bmp)
    $g.TextRenderingHint='AntiAliasGridFit'
    $name=if($size -ge 22){'Segoe UI Semibold'}else{'Segoe UI'}
    $font=[Drawing.Font]::new($name,$size,[Drawing.FontStyle]::Regular,[Drawing.GraphicsUnit]::Pixel)
    if($font.Name -notlike 'Segoe UI*'){throw 'Segoe UI is required'}
    $fmt=[Drawing.StringFormat]::GenericTypographic
    $fmt.FormatFlags=$fmt.FormatFlags -bor [Drawing.StringFormatFlags]::MeasureTrailingSpaces
    foreach($code in $chars){
        $g.Clear([Drawing.Color]::Black)
        $s=[string][char]$code
        $g.DrawString($s,$font,[Drawing.Brushes]::White,1,-1,$fmt)
        $advance=[Math]::Round($g.MeasureString($s,$font,1000,$fmt).Width)
        $writer.Write([byte]$advance)
        for($y=0;$y -lt $h;$y++){
            for($x=0;$x -lt $w;$x+=2){
                $writer.Write([byte](($bmp.GetPixel($x,$y).R -band 240) -bor ($bmp.GetPixel(($x+1),$y).R -shr 4)))
            }
        }
    }
    $font.Dispose();$g.Dispose();$bmp.Dispose()
}
$writer.Dispose()
Write-Host "$($chars.Count) glyphs, Noto Sans SC (Browser subset)"
