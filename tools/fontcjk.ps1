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
$arr=[int[]]@($chars)
$src=@'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Drawing.Drawing2D;
using System.IO;
public static class CjkFontGen18 {
  public static void Run(int[] cps,string path){
    int W=32;
    using(var bmp=new Bitmap(W,W,PixelFormat.Format32bppArgb))
    using(var g=Graphics.FromImage(bmp))
    using(var ms=new MemoryStream()){
      g.TextRenderingHint=TextRenderingHint.ClearTypeGridFit;
      g.PixelOffsetMode=PixelOffsetMode.HighQuality;
      using(var font=new Font("Microsoft YaHei",16,FontStyle.Regular,GraphicsUnit.Pixel))
      using(var fmt=new StringFormat(StringFormat.GenericTypographic)){
        if(font.Name.IndexOf("YaHei")<0 && font.Name.IndexOf("雅黑")<0) throw new Exception("Microsoft YaHei is required");
        int[] offs=new int[cps.Length];
        for(int k=0;k<cps.Length;k++){
          offs[k]=(int)ms.Position;
          g.Clear(Color.Black);
          g.DrawString(((char)cps[k]).ToString(),font,Brushes.White,0,-1,fmt);
          byte[] vals=new byte[18*16];
          // One global vertical offset for every glyph keeps the typeface's
          // shared baseline; per-glyph ink centring made neighbours bounce.
          for(int y=0;y<18;y++)for(int x=0;x<16;x++)
            vals[y*16+x]=(byte)Math.Round(bmp.GetPixel(x,y+1).R*15/255.0);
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
[CjkFontGen18]::Run($arr,"$PWD\build\fontcjk.bin")