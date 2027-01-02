Add-Type -AssemblyName System.Drawing
$chars=[Collections.Generic.SortedSet[int]]::new()
$enc=[Text.Encoding]::GetEncoding(936)
for($hi=0xA1;$hi -le 0xF7;$hi++){
  for($lo=0xA1;$lo -le 0xFE;$lo++){
    $s=$enc.GetString([byte[]]@([byte]$hi,[byte]$lo))
    if($s.Length -eq 1){$cp=[int][char]$s;if($cp -ge 128){[void]$chars.Add($cp)}}
  }
}
foreach($r in @(@(0x2000,0x206F),@(0x3000,0x303F),@(0x3041,0x3096),@(0x30A1,0x30FA),@(0xFF01,0xFF5E),@(0xFFE0,0xFFE5))){
  for($cp=$r[0];$cp -le $r[1];$cp++){[void]$chars.Add($cp)}
}
Get-ChildItem user,drivers,kernel -Include '*.c','*.h' -Recurse | ForEach-Object {
  foreach($c in ([IO.File]::ReadAllText($_.FullName)).ToCharArray()) {
    if([int]$c -ge 128){[void]$chars.Add([int]$c)}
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
public static class CjkFontGen18 {
  public static void Run(int[] cps,string path,string fontFile){
    const int S=4,W=32*S,H=32*S;
    using(var pfc=new PrivateFontCollection())
    using(var bmp=new Bitmap(W,H,PixelFormat.Format32bppArgb))
    using(var g=Graphics.FromImage(bmp))
    using(var ms=new MemoryStream()){
      pfc.AddFontFile(fontFile);
      FontFamily fam=null;
      foreach(FontFamily f in pfc.Families){fam=f;break;}
      if(fam==null)throw new Exception("HarmonyOS font is required");
      // Render at 4x and box-filter down to the 16px cell so fallback web text
      // keeps the real HarmonyOS outlines with smooth grayscale coverage.
      g.TextRenderingHint=TextRenderingHint.AntiAlias;
      g.PixelOffsetMode=PixelOffsetMode.HighQuality;
      byte[] px=new byte[W*H*4];
      using(var font=new Font(fam,16*S,FontStyle.Regular,GraphicsUnit.Pixel))
      using(var fmt=new StringFormat(StringFormat.GenericTypographic)){
        int[] offs=new int[cps.Length];
        for(int k=0;k<cps.Length;k++){
          offs[k]=(int)ms.Position;
          g.Clear(Color.Black);
          g.DrawString(((char)cps[k]).ToString(),font,Brushes.White,0,-S,fmt);
          var bd=bmp.LockBits(new Rectangle(0,0,W,H),ImageLockMode.ReadOnly,PixelFormat.Format32bppArgb);
          for(int row=0;row<H;row++)Marshal.Copy(bd.Scan0+row*bd.Stride,px,row*W*4,W*4);
          bmp.UnlockBits(bd);
          byte[] vals=new byte[18*16];
          // One global vertical offset for every glyph keeps the typeface's
          // shared baseline; per-glyph ink centring made neighbours bounce.
          for(int y=0;y<18;y++)for(int x=0;x<16;x++){
            int sum=0;
            for(int sy=0;sy<S;sy++)for(int sx=0;sx<S;sx++){
              int o=(((y+1)*S+sy)*W+(x*S+sx))*4;
              sum+=px[o+2];
            }
            vals[y*16+x]=(byte)Math.Round((sum/(S*S))*15/255.0);
          }
          for(int y=0;y<18;y++){
            int m=0;
            for(int x=0;x<16;x++) if(vals[y*16+x]!=0) m|=0x8000>>x;
            ms.WriteByte((byte)(m>>8));ms.WriteByte((byte)(m&255));
          }
          int cnt=0; byte cur=0;
          for(int i=0;i<18*16;i++) if(vals[i]!=0){
            if((cnt&1)==0) cur=(byte)(vals[i]<<4); else { cur|=(byte)vals[i]; ms.WriteByte(cur); }
            cnt++;
          }
          if((cnt&1)!=0) ms.WriteByte(cur);
        }
        using(var fs=File.Create(path))
        using(var bw=new BinaryWriter(fs)){
          int hdr=4+cps.Length*2+cps.Length*4;
          bw.Write(cps.Length);
          foreach(int c in cps) bw.Write((ushort)c);
          foreach(int o in offs) bw.Write((uint)(o+hdr));
          bw.Write(ms.ToArray());
        }
        Console.WriteLine("{0} CJK glyphs packed 16x18 ({1} bytes)",cps.Length,new FileInfo(path).Length);
      }
    }
  }
}
'@
$refs=@("$PSHOME\System.Drawing.Common.dll","$PSHOME\System.Drawing.Primitives.dll","$PSHOME\System.Runtime.dll","$PSHOME\System.Console.dll","$PSHOME\System.Collections.dll","$PSHOME\System.Private.Windows.GdiPlus.dll","$PSHOME\System.Private.Windows.Core.dll")
Add-Type -TypeDefinition $src -ReferencedAssemblies $refs -IgnoreWarnings
[CjkFontGen18]::Run($arr,"$PWD\build\fontcjk.bin",(Resolve-Path "$PWD\resources\fonts\HarmonyOS_Sans_SC_Regular.ttf").Path)