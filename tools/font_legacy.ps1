Add-Type -AssemblyName System.Drawing
$chars=[Collections.Generic.SortedSet[int]]::new()
32..126 | ForEach-Object { [void]$chars.Add($_) }
# Web content beyond ASCII: Latin-1 letters (æ, accents), IPA Extensions and
# Spacing Modifier Letters (phonetic transcriptions such as /ɪɡˈzɑːmpl/),
# plus General Punctuation (curly quotes, dashes, ellipsis, bullets).
foreach($range in @(@(0xA0,0xFF),@(0x250,0x2AF),@(0x2B0,0x2FF),@(0x2000,0x206F))){
    $range[0]..$range[1] | ForEach-Object { [void]$chars.Add($_) }
}
Get-ChildItem user -Include '*.c','*.h' -Recurse | ForEach-Object {
    foreach($c in ([IO.File]::ReadAllText($_.FullName)).ToCharArray()) {
        if([int]$c -ge 128){[void]$chars.Add([int]$c)}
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
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Drawing.Drawing2D;
using System.IO;
using System.Runtime.InteropServices;
public static class StatkyFontAtlas {
  public static void Run(int[] cps, string outPath, string regularFile, string mediumFile) {
    const int S=4;
    using(var pfc=new PrivateFontCollection())
    using(var bw=new BinaryWriter(File.Create(outPath))){
      pfc.AddFontFile(regularFile); pfc.AddFontFile(mediumFile);
      FontFamily famReg=null, famMed=null;
      foreach(FontFamily f in pfc.Families){ if(f.Name.Contains("Medium")) famMed=f; else famReg=f; }
      if(famReg==null || famMed==null) throw new Exception("HarmonyOS Sans SC Regular/Medium are required");
      bw.Write(cps.Length);
      foreach(int c in cps) bw.Write((ushort)c);
      foreach(int size in new int[]{14,16,22,30}){
        int w=size+4, h=size+8;
        FontFamily family=size>=22?famMed:famReg;
        using(var bmpReg=new Bitmap(w,h,PixelFormat.Format32bppArgb))
        using(var gReg=Graphics.FromImage(bmpReg))
        using(var bmpHi=new Bitmap(w*S,h*S,PixelFormat.Format32bppArgb))
        using(var gHi=Graphics.FromImage(bmpHi))
        using(var regFont=new Font(family,size,FontStyle.Regular,GraphicsUnit.Pixel))
        using(var hiFont=new Font(family,size*S,FontStyle.Regular,GraphicsUnit.Pixel))
        using(var fmt=new StringFormat(StringFormat.GenericTypographic))
        using(var fmtHi=new StringFormat(StringFormat.GenericTypographic)){
          fmt.FormatFlags|=StringFormatFlags.MeasureTrailingSpaces;
          fmtHi.FormatFlags|=StringFormatFlags.MeasureTrailingSpaces;
          // Latin/punctuation keeps the original hinted grayscale rasterizer.
          gReg.TextRenderingHint=TextRenderingHint.AntiAliasGridFit;
          // Hanzi is supersampled from large grayscale outlines and box-filtered
          // down to the UI cell. This preserves HarmonyOS Sans SC shapes at sizes
          // where GDI's hinted CJK rasterizer produces ragged 1-bit stems.
          gHi.TextRenderingHint=TextRenderingHint.AntiAlias;
          gHi.PixelOffsetMode=PixelOffsetMode.HighQuality;
          byte[] regPx=new byte[w*h*4], hiPx=new byte[w*S*h*S*4];
          foreach(int code in cps){
            string s=((char)code).ToString();
            int advance=(int)Math.Round(gReg.MeasureString(s,regFont,1000,fmt).Width);
            bw.Write((byte)advance);
            bool cjk=code>=0x2E80;
            if(cjk){
              gHi.Clear(Color.Black);
              gHi.DrawString(s,hiFont,Brushes.White,S,-S,fmtHi);
              var bd=bmpHi.LockBits(new Rectangle(0,0,w*S,h*S),ImageLockMode.ReadOnly,PixelFormat.Format32bppArgb);
              for(int row=0;row<h*S;row++)Marshal.Copy(bd.Scan0+row*bd.Stride,hiPx,row*w*S*4,w*S*4);
              bmpHi.UnlockBits(bd);
              for(int y=0;y<h;y++)for(int x=0;x<w;x+=2){
                int v0=0,v1=0;
                for(int k=0;k<2;k++){
                  int sum=0;
                  for(int sy=0;sy<S;sy++)for(int sx=0;sx<S;sx++){
                    int o=(((y*S+sy)*w*S)+(x+k)*S+sx)*4;
                    sum+=hiPx[o+2];
                  }
                  int v=(sum*15+(S*S*128))/(S*S*255);
                  if(k==0)v0=v;else v1=v;
                }
                bw.Write((byte)((v0<<4)|v1));
              }
            }else{
              gReg.Clear(Color.Black);
              gReg.DrawString(s,regFont,Brushes.White,1,-1,fmt);
              var bd=bmpReg.LockBits(new Rectangle(0,0,w,h),ImageLockMode.ReadOnly,PixelFormat.Format32bppArgb);
              for(int row=0;row<h;row++)Marshal.Copy(bd.Scan0+row*bd.Stride,regPx,row*w*4,w*4);
              bmpReg.UnlockBits(bd);
              for(int y=0;y<h;y++)for(int x=0;x<w;x+=2){
                int r0=regPx[(y*w+x)*4+2], r1=regPx[(y*w+x+1)*4+2];
                bw.Write((byte)(((r0>>4)<<4)|(r1>>4)));
              }
            }
          }
        }
      }
    }
  }
}
'@
$refs=@("$PSHOME\System.Drawing.Common.dll","$PSHOME\System.Drawing.Primitives.dll","$PSHOME\System.Runtime.dll","$PSHOME\System.Console.dll","$PSHOME\System.Collections.dll","$PSHOME\System.Private.Windows.GdiPlus.dll","$PSHOME\System.Private.Windows.Core.dll")
Add-Type -TypeDefinition $src -ReferencedAssemblies $refs -IgnoreWarnings
[StatkyFontAtlas]::Run($arr,"$PWD\build\font_rescue.bin",(Resolve-Path "$PWD\resources\fonts\HarmonyOS_Sans_SC_Regular.ttf").Path,(Resolve-Path "$PWD\resources\fonts\HarmonyOS_Sans_SC_Medium.ttf").Path)
Write-Host "$($arr.Length) glyphs, HarmonyOS Sans SC"
