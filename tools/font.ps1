Add-Type -AssemblyName System.Drawing
$chars=[Collections.Generic.SortedSet[int]]::new()
32..126 | ForEach-Object { [void]$chars.Add($_) }
# Web content beyond ASCII: Latin-1 letters (æ, accents), IPA Extensions and
# Spacing Modifier Letters (phonetic transcriptions such as /ɪɡˈzɑːmpl/),
# plus General Punctuation (curly quotes, dashes, ellipsis, bullets).
foreach($range in @(@(0xA0,0xFF),@(0x250,0x2AF),@(0x2B0,0x2FF),@(0x2000,0x206F))){
    $range[0]..$range[1] | ForEach-Object { [void]$chars.Add($_) }
}
foreach($dir in @('user','sdk','kernel','common')){
    if(!(Test-Path $dir)){continue}
    Get-ChildItem $dir -Include '*.c','*.h' -Recurse | ForEach-Object {
        foreach($c in ([IO.File]::ReadAllText($_.FullName)).ToCharArray()) {
            if([int]$c -ge 128){[void]$chars.Add([int]$c)}
        }
    }
}
if(Test-Path docs){
    Get-ChildItem docs -Include '*.html','*.htm' -Recurse | ForEach-Object {
        foreach($c in ([IO.File]::ReadAllText($_.FullName)).ToCharArray()) {
            if([int]$c -ge 128){[void]$chars.Add([int]$c)}
        }
    }
}
$arr=[int[]]@($chars)
$src=@'
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.IO;

// Statky vector font container ("VEC1").
// Glyphs keep the TrueType outline geometry (flattened curves in 1/1000 em
// units relative to the baseline) plus hinted advances for the four UI sizes.
// The OS rasterizes these outlines at runtime with anti-aliased coverage, so
// text is no longer baked into fixed-size bitmaps.
public static class StatkyVectorFont {
  const uint MAGIC = 0x31434556u; // "VEC1"
  static float Baseline(FontFamily fam) {
    return (float)(fam.GetCellAscent(FontStyle.Regular) * 1000.0 / fam.GetEmHeight(FontStyle.Regular));
  }
  static void WriteOutline(string s, FontFamily fam, StringFormat fmt, float flatness, float baseline, BinaryWriter bw) {
    using (var p = new GraphicsPath()) {
      p.AddString(s, fam, 0, 1000.0f, new PointF(0, 0), fmt);
      p.Flatten(null, flatness);
      PointF[] pts = p.PathPoints;
      byte[] ty = p.PathTypes;
      int ncont = 0;
      for (int i = 0; i < pts.Length; i++) if ((ty[i] & 0x80) != 0) ncont++;
      bw.Write((ushort)ncont);
      int start = 0;
      for (int i = 0; i < pts.Length; i++) {
        if ((ty[i] & 0x80) == 0) continue;
        int count = i - start + 1;
        if (count < 2) { bw.Write((ushort)0); start = i + 1; continue; }
        bw.Write((ushort)count);
        for (int k = start; k <= i; k++) {
          int x = (int)Math.Round(pts[k].X);
          int y = (int)Math.Round(pts[k].Y - baseline);
          if (x < -32000) x = -32000; if (x > 32000) x = 32000;
          if (y < -32000) y = -32000; if (y > 32000) y = 32000;
          bw.Write((short)x); bw.Write((short)y);
        }
        start = i + 1;
      }
    }
  }
  public static void Run(int[] cps, string outPath, string regularFile, string mediumFile) {
    using (var pfc = new PrivateFontCollection()) {
      pfc.AddFontFile(regularFile); pfc.AddFontFile(mediumFile);
      FontFamily famReg = null, famMed = null;
      foreach (FontFamily f in pfc.Families) { if (f.Name.Contains("Medium")) famMed = f; else famReg = f; }
      if (famReg == null || famMed == null) throw new Exception("HarmonyOS Sans SC Regular/Medium are required");
      float baseReg = Baseline(famReg), baseMed = Baseline(famMed);
      using (var measureBmp = new Bitmap(1, 1))
      using (var mg = Graphics.FromImage(measureBmp))
      using (var fReg14 = new Font(famReg, 14, FontStyle.Regular, GraphicsUnit.Pixel))
      using (var fReg16 = new Font(famReg, 16, FontStyle.Regular, GraphicsUnit.Pixel))
      using (var fMed22 = new Font(famMed, 22, FontStyle.Regular, GraphicsUnit.Pixel))
      using (var fMed30 = new Font(famMed, 30, FontStyle.Regular, GraphicsUnit.Pixel))
      using (var fmt = new StringFormat(StringFormat.GenericTypographic)) {
        fmt.FormatFlags |= StringFormatFlags.MeasureTrailingSpaces;
        var recMs = new MemoryStream();
        var rw = new BinaryWriter(recMs);
        uint[] offsets = new uint[cps.Length];
        for (int i = 0; i < cps.Length; i++) {
          offsets[i] = (uint)recMs.Position;
          string s = ((char)cps[i]).ToString();
          byte a0 = (byte)Math.Round(mg.MeasureString(s, fReg14, 1000, fmt).Width);
          byte a1 = (byte)Math.Round(mg.MeasureString(s, fReg16, 1000, fmt).Width);
          byte a2 = (byte)Math.Round(mg.MeasureString(s, fMed22, 1000, fmt).Width);
          byte a3 = (byte)Math.Round(mg.MeasureString(s, fMed30, 1000, fmt).Width);
          rw.Write(new byte[] { a0, a1, a2, a3 });
          WriteOutline(s, famReg, fmt, 2.5f, baseReg, rw);
          WriteOutline(s, famMed, fmt, 2.5f, baseMed, rw);
        }
        rw.Flush();
        using (var fs = File.Create(outPath))
        using (var bw = new BinaryWriter(fs)) {
          bw.Write(MAGIC);
          bw.Write((uint)cps.Length);
          foreach (int c in cps) bw.Write((ushort)c);
          foreach (uint o in offsets) bw.Write(o);
          bw.Write(recMs.ToArray());
        }
        Console.WriteLine("{0} vector glyphs ({1} bytes, baseline {2}/{3})", cps.Length, new FileInfo(outPath).Length, baseReg, baseMed);
      }
    }
  }
}
'@
$refs=@("$PSHOME\System.Drawing.Common.dll","$PSHOME\System.Drawing.Primitives.dll","$PSHOME\System.Runtime.dll","$PSHOME\System.Console.dll","$PSHOME\System.Collections.dll","$PSHOME\System.Private.Windows.GdiPlus.dll","$PSHOME\System.Private.Windows.Core.dll")
Add-Type -TypeDefinition $src -ReferencedAssemblies $refs -IgnoreWarnings
[StatkyVectorFont]::Run($arr,"$PWD\build\font.bin",(Resolve-Path "$PWD\resources\fonts\HarmonyOS_Sans_SC_Regular.ttf").Path,(Resolve-Path "$PWD\resources\fonts\HarmonyOS_Sans_SC_Medium.ttf").Path)
