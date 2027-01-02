// Original filled app icons (0..9) and Lucide system symbols (10..19).
// Lucide (ISC, https://lucide.dev). Rasterize each size independently.
const fs=require('fs'),zlib=require('zlib');
const COUNT=22,TINT=0x2563eb,STROKE=1.75,SCALE=2;
// Filled symbols in a common 24-unit view box. The small system glyphs
// below stay monochrome so they can sit next to labels.
function artwork(id,x,y){
 const rect=(l,t,w,h,r=0)=>{
  const a=Math.max(l+r-x,0,x-l-w+r),b=Math.max(t+r-y,0,y-t-h+r);
  return a*a+b*b<=r*r;
 };
 const disc=(cx,cy,r)=>(x-cx)**2+(y-cy)**2<=r*r;
 const ramp=(a,b,t)=>{
  t=Math.max(0,Math.min(1,t));
  return [16,8,0].reduce((v,k)=>v|(Math.round(((a>>k)&255)*(1-t)+((b>>k)&255)*t)<<k),0);
 };
 const blue=ramp(0x25c4ff,0x0951cc,(y+x*.35-4)/21);
 switch(id){
 case 0:{
  // Folded S with a common diagonal through the two bands.
  const u=x+(y-12)*.32;
  if(u<3||u>21)return 0;
  if(y>=2&&y<7)return 0x139de8;
  if(y>=17&&y<22)return 0x0948b6;
  if(y>=7&&y<17&&Math.abs(u-3-(y-5)*1.29)<5)return 0x086ad8;
  return 0;
 }
 case 1:{
  // Three independent columns with a common baseline.
  if(rect(2,11,5.6,10,1.5))return 0x13b5c5;
  if(rect(9.2,3,5.6,18,1.5))return 0x1579e6;
  if(rect(16.4,7,5.6,14,1.5))return 0x4956cc;
  return 0;
 }
 case 2:
  if(rect(3,2,18,20,3)){
   if(x+y>36)return 0xe78211;
   if(rect(6,7,12,1.6,.8)||rect(6,11,10,1.6,.8)||rect(6,15,6,1.6,.8))return 0x974418;
   return ramp(0xffec94,0xffb42e,y/22);
  }return 0;
 case 3:
  if(rect(1,8,22,13,2))return ramp(0xffdf58,0xffb327,(y-8)/13);
  if(rect(3,6.6,18,6,1))return 0xfff6cd;
  if(rect(1,3,10,9,2)||rect(1,5.4,22,10,2))return 0xed8813;
  return 0;
 case 4:
  if(!rect(1,2,22,20,3))return 0;
  if(disc(16,8,2.5))return 0xffeba1;
  if(y>13+Math.abs(x-17)*.65)return 0x174fbc;
  return y>10+Math.abs(x-7)*.72?0x09a7ae:ramp(0x5486ff,0x82e4ff,y/14);
 case 5:
  if(!rect(4,1,16,22,2)||x-y>13)return 0;
  if(x>=14&&y<=7)return 0x77b6ef;
  if(rect(7,10,10,1.5,.7)||rect(7,14,10,1.5,.7)||rect(7,18,6,1.5,.7))return 0x2060ac;
  return ramp(0xe5f5ff,0x93c7fd,y/23);
 case 6:
  if(rect(8,8,8,8,1))return blue;
  if(rect(4,4,16,16,3))return 0x435879;
  if((rect(6,2,12,20)||rect(2,6,20,12))&&(x%4<2&&x>=6&&x<=18||y%4<2&&y>=6&&y<=18))return 0x8fa5bb;
  return 0;
 case 7:
  if(disc(18,16,1.15))return 0x42f2bc;
  if(rect(2,12,20,7,2))return 0x445774;
  if(y>=5&&y<15&&Math.abs(x-12)<=7+(y-5)/3)return ramp(0xb5cadf,0x859ab4,(y-5)/9);
  return 0;
 case 8:{
  // Six broad teeth separated by circular recesses.
  const dx=Math.abs(x-12),dy=Math.abs(y-12);
  const r=Math.hypot(dx,dy);
  if(r>10.7)return 0;
  if(r<3.78)return ramp(0x074671,0x148ec9,(y-8.2)/7.6);
  if(r<4.98)return 0xf5f7fa;
  const recess=Math.max(dy,dx*.8660254+dy*.5);
  if(r*r+11.75*11.75-23.5*recess<3.94*3.94)return 0;
  return ramp(0x979aa3,0x424752,(y+.34*(x-12)-1)/22);
 }
 case 9:{
  // Crossed screwdriver and open-end wrench, in local diagonal coordinates.
  const u=(x-y)*Math.SQRT1_2,v=(x+y-24)*Math.SQRT1_2;
  const a=Math.abs(u),b=Math.abs(v);
  if(Math.hypot(u+9,v)<3.15)return Math.hypot(u+9,v)<1.18?0:0x0871ca;
  if(u<1.4&&u>-9&&b<2.5)return ramp(0x085bbf,0x27b1f5,(u+9)/10);
  if(Math.hypot(u-7.6,v)<4.95)return u>7.3&&b<2.3?0:0x536983;
  if(u>=1.4&&u<7&&b<2.1)return 0x536983;
  if(v>2.6&&v<12&&a<2.5&&Math.hypot(Math.max(0,v-9.5),u)<2.5)return 0xf19a18;
  if(v>1.8&&v<3.5&&a<3.05)return 0xd26c0a;
  if(v>-12&&v<3&&a<(v<-8?1.75:1.1))return 0x70839c;
  return 0;
 }
 case 10:{
  // Terminal: a rounded terminal window, dark body, blue title band and a
  // bold prompt chevron + cursor block.
  if(!rect(1.5,3,21,18,3.5))return 0;
  const outline=!rect(2.85,4.35,18.3,15.3,2.6);
  if(outline)return ramp(0x5387ff,0x1a58d8,(y-3)/18);
  if(y<6.6)return ramp(0x4b86ff,0x1f62e0,(y-4.35)/2.2);
  const body=ramp(0x2b2f36,0x15181d,(y-6.6)/13);
  const seg=(ax,ay,bx,by)=>{
   const dx=bx-ax,dy=by-ay,l=dx*dx+dy*dy;
   let u=l?((x-ax)*dx+(y-ay)*dy)/l:0;
   if(u<0)u=0;else if(u>1)u=1;
   return Math.hypot(ax+dx*u-x,ay+dy*u-y);
  };
  if(seg(7.2,9.6,10.4,12.6)<0.68)return 0xeaf2ff;
  if(seg(10.4,12.6,7.2,15.6)<0.68)return 0xeaf2ff;
  if(rect(12.2,14.95,4.8,1.3,0.65))return 0xeaf2ff;
  return body;
 }
 case 21:{
  // Sun Valley / Fluent 3D globe: glossy blue sphere with soft green landmasses.
  const dx=x-12,dy=y-12,r=Math.sqrt(dx*dx+dy*dy);
  if(r>11.0)return 0;
  const t=Math.max(0,Math.min(1,(dx*0.30+dy*0.55+10.5)/21));
  let c=ramp(0x9be7ff,0x0a55d8,t);
  const hx=dx+3.8,hy=dy+4.2,hd=Math.sqrt(hx*hx+hy*hy);
  if(hd<4.6)c=ramp(c,0xffffff,(1-hd/4.6)*0.5);
  const na=(dx+4.3)*(dx+4.3)/13.0+(dy+3.0)*(dy+3.0)/8.0<1;
  const sa=(dx+1.6)*(dx+1.6)/5.5+(dy-4.8)*(dy-4.8)/12.0<1;
  const eu=(dx-3.4)*(dx-3.4)/5.2+(dy+3.8)*(dy+3.8)/3.6<1;
  const af=(dx-3.2)*(dx-3.2)/6.4+(dy-2.7)*(dy-2.7)/10.0<1;
  const isl=(dx+0.6)*(dx+0.6)/0.8+(dy+0.3)*(dy+0.3)/0.7<1;
  if(na||sa||eu||af||isl){
   const lt=Math.max(0,Math.min(1,(y+dx*0.25)/24));
   c=ramp(0x86eb9a,0x12a26b,lt);
  }
  if(r>9.3){
   const sh=Math.max(0,Math.min(1,(r-9.3)/1.7))*(dx+dy>4?0.36:0.08);
   c=ramp(c,0x0a3c9c,sh);
  }
  if(r>10.2 && dx+dy<-8)c=ramp(c,0xc8f2ff,0.35);
  return c;
 }
 }
}
// --- Lucide line icons ------------------------------------------------------
const LUCIDE=[
 // 10 cpu
 ['d:M12 20v2m0-20v2m5 16v2m0-20v2M2 12h2m-2 5h2M2 7h2m16 5h2m-2 5h2M20 7h2M7 20v2M7 2v2',
  'r:4,4,16,16,2','r:8,8,8,8,1'],
 // 11 monitor
 ['r:2,3,20,14,2','d:M8 21h8m-4-4v4'],
 // 12 memory-stick
 ['d:M12 12v-2m0 8v-2m4-4v-2m0 8v-2M2 11h1.5M20 18v-2m.5-5H22M4 18v-2m4-4v-2m0 8v-2',
  'r:2,6,20,10,2'],
 // 13 info
 ['c:12,12,10','d:M12 16v-4m0-4h.01'],
 // 14 hard-drive
 ['d:M10 16h.01m-7.798-4.423a2 2 0 0 0-.212.896V18a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2v-5.527a2 2 0 0 0-.212-.896L18.55 5.11A2 2 0 0 0 16.76 4H7.24a2 2 0 0 0-1.79 1.11zm19.734.436H2.054M6 16h.01'],
 // 15 power
 ['d:M12 2v10m6.4-5.4a9 9 0 1 1-12.77.04'],
 // 16 wifi (status connected)
 ['d:M12 20h.01','d:M2 8.82a15 15 0 0 1 20 0','d:M5 12.859a10 10 0 0 1 14 0','d:M8.5 16.429a5 5 0 0 1 7 0'],
 // 17 wifi-off (status disconnected)
 ['d:M12 20h.01','d:M8.5 16.429a5 5 0 0 1 7 0','d:M5 12.859a10 10 0 0 1 5.17-2.69','d:M19 12.859a10 10 0 0 0-2.007-1.523','d:M2 8.82a15 15 0 0 1 4.177-2.643','d:M22 8.82a15 15 0 0 0-11.288-3.764','d:m2 2 20 20'],
 // 18 ethernet-port (no adapter)
 ['d:M10 8v1','d:M14 8v1','d:M18 8v1','d:M19 17a2 2 0 0 0-1.765 1.059l-.47.882A2 2 0 0 1 15 20H9a2 2 0 0 1-1.765-1.059l-.47-.882A2 2 0 0 0 5 17H4a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h16a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2z','d:M6 8v1'],
 // 19 globe (internet reachable)
 ['c:12,12,10','d:M12 2a14.5 14.5 0 0 0 0 20 14.5 14.5 0 0 0 0-20','d:M2 12h20'],
];
function flattenPath(d){
 const t=d.match(/[MmLlHhVvCcSsQqTtAaZz]|-?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?/g)||[];
 const polys=[];let poly=null,x=0,y=0,sx=0,sy=0,pcx=0,pcy=0,prev='',i=0,cmd='';
 const num=()=>Number(t[i++]);
 const line=(nx,ny)=>{poly.push([nx,ny]);x=nx;y=ny;};
 const cubic=(x1,y1,x2,y2,nx,ny)=>{
  const s=Math.max(4,Math.min(32,Math.ceil(Math.hypot(x1-x,y1-y)+Math.hypot(x2-x1,y2-y1)+Math.hypot(nx-x2,ny-y2))));
  for(let k=1;k<=s;k++){const u=k/s,v=1-u;
   const px=v*v*v*x+3*v*v*u*x1+3*v*u*u*x2+u*u*u*nx,py=v*v*v*y+3*v*v*u*y1+3*v*u*u*y2+u*u*u*ny;
   poly.push([px,py]);}
  x=nx;y=ny;
 };
 const arc=(rx,ry,rot,large,sweep,nx,ny)=>{
  if(!rx||!ry){line(nx,ny);return;}
  rx=Math.abs(rx);ry=Math.abs(ry);const ph=rot*Math.PI/180,cs=Math.cos(ph),sn=Math.sin(ph);
  const dx=(x-nx)/2,dy=(y-ny)/2,xp=cs*dx+sn*dy,yp=-sn*dx+cs*dy;
  const lam=xp*xp/(rx*rx)+yp*yp/(ry*ry);if(lam>1){const q=Math.sqrt(lam);rx*=q;ry*=q;}
  const n=rx*rx*ry*ry-rx*rx*yp*yp-ry*ry*xp*xp,dn=rx*rx*yp*yp+ry*ry*xp*xp;
  const co=(large!==sweep?1:-1)*Math.sqrt(Math.max(0,n/dn));
  const cxp=co*rx*yp/ry,cyp=-co*ry*xp/rx;
  const cx=cs*cxp-sn*cyp+(x+nx)/2,cy=sn*cxp+cs*cyp+(y+ny)/2;
  const ang=(ux,uy,vx,vy)=>{const a=Math.atan2(ux*vy-uy*vx,ux*vx+uy*vy);return a;};
  const a1=ang(1,0,(xp-cxp)/rx,(yp-cyp)/ry);
  let da=ang((xp-cxp)/rx,(yp-cyp)/ry,(-xp-cxp)/rx,(-yp-cyp)/ry);
  if(!sweep&&da>0)da-=2*Math.PI;if(sweep&&da<0)da+=2*Math.PI;
  const s=Math.max(2,Math.ceil(Math.abs(da)/(Math.PI/12)));
  for(let k=1;k<=s;k++){const a=a1+da*k/s;
   poly.push([cx+cs*rx*Math.cos(a)-sn*ry*Math.sin(a),cy+sn*rx*Math.cos(a)+cs*ry*Math.sin(a)]);}
  x=nx;y=ny;
 };
 for(;;){
  if(i>=t.length)break;
  if(/[A-Za-z]/.test(t[i]))cmd=t[i++];
  const rel=cmd===cmd.toLowerCase(),C=cmd.toUpperCase();
  if(C==='Z'){if(poly){poly.push([sx,sy]);x=sx;y=sy;}prev='Z';continue;}
  if(C==='M'){const nx=num(),ny=num();if(rel){x+=nx;y+=ny;}else{x=nx;y=ny;}sx=x;sy=y;poly=[[x,y]];polys.push(poly);prev='M';
   cmd=rel?'l':'L';continue;}
  if(C==='L'){const nx=num(),ny=num();line(rel?x+nx:nx,rel?y+ny:ny);prev='L';continue;}
  if(C==='H'){const nx=num();line(rel?x+nx:nx,y);prev='H';continue;}
  if(C==='V'){const ny=num();line(x,rel?y+ny:ny);prev='V';continue;}
  if(C==='C'){const a=num(),b=num(),c=num(),e=num(),f=num(),g=num();
   const x1=rel?x+a:a,y1=rel?y+b:b,x2=rel?x+c:c,y2=rel?y+e:e,nx=rel?x+f:f,ny=rel?y+g:g;
   cubic(x1,y1,x2,y2,nx,ny);pcx=x2;pcy=y2;prev='C';continue;}
  if(C==='S'){const c=num(),e=num(),f=num(),g=num();
   const x1=prev==='C'||prev==='S'?2*x-pcx:x,y1=prev==='C'||prev==='S'?2*y-pcy:y;
   const x2=rel?x+c:c,y2=rel?y+e:e,nx=rel?x+f:f,ny=rel?y+g:g;
   cubic(x1,y1,x2,y2,nx,ny);pcx=x2;pcy=y2;prev='S';continue;}
  if(C==='Q'){const a=num(),b=num(),nx0=num(),ny0=num();
   const qx=rel?x+a:a,qy=rel?y+b:b,nx=rel?x+nx0:nx0,ny=rel?y+ny0:ny0;
   const x1=x+2*(qx-x)/3,y1=y+2*(qy-y)/3,x2=nx+2*(qx-nx)/3,y2=ny+2*(qy-ny)/3;
   cubic(x1,y1,x2,y2,nx,ny);pcx=qx;pcy=qy;prev='Q';continue;}
  if(C==='T'){const nx0=num(),ny0=num();
   const qx=prev==='Q'||prev==='T'?2*x-pcx:x,qy=prev==='Q'||prev==='T'?2*y-pcy:y;
   const nx=rel?x+nx0:nx0,ny=rel?y+ny0:ny0;
   const x1=x+2*(qx-x)/3,y1=y+2*(qy-y)/3,x2=nx+2*(qx-nx)/3,y2=ny+2*(qy-ny)/3;
   cubic(x1,y1,x2,y2,nx,ny);pcx=qx;pcy=qy;prev='T';continue;}
  if(C==='A'){const rx=num(),ry=num(),rot=num(),large=num(),sweep=num(),nx0=num(),ny0=num();
   arc(rx,ry,rot,!!large,!!sweep,rel?x+nx0:nx0,rel?y+ny0:ny0);prev='A';continue;}
  i++;
 }
 return polys;
}
function circlePoly(cx,cy,r){const p=[];const n=Math.max(24,Math.ceil(r*12));for(let k=0;k<=n;k++){const a=k*2*Math.PI/n;p.push([cx+r*Math.cos(a),cy+r*Math.sin(a)]);}return p;}
function rrectPoly(x,y,w,h,r){
 const d=`M${x+r} ${y}H${x+w-r}A${r} ${r} 0 0 1 ${x+w} ${y+r}V${y+h-r}A${r} ${r} 0 0 1 ${x+w-r} ${y+h}H${x+r}A${r} ${r} 0 0 1 ${x} ${y+h-r}V${y+r}A${r} ${r} 0 0 1 ${x+r} ${y}Z`;
 return flattenPath(d)[0];
}
function segments(def){
 const polys=[];
 for(const el of def){
  if(el[0]==='d')polys.push(...flattenPath(el.slice(2)));
  else if(el[0]==='c'){const a=el.slice(2).split(',').map(Number);polys.push(circlePoly(a[0],a[1],a[2]));}
  else if(el[0]==='r'){const a=el.slice(2).split(',').map(Number);polys.push(rrectPoly(a[0],a[1],a[2],a[3],a[4]||0));}
 }
 const segs=[];
 for(const p of polys)for(let k=1;k<p.length;k++)
  segs.push([p[k-1][0]*SCALE,p[k-1][1]*SCALE,p[k][0]*SCALE,p[k][1]*SCALE]);
 return segs;
}

// Decode the project logo (icon.png, 8-bit RGBA non-interlaced) so icon 0 in
// the app sheet is always the current Statky brand mark from the repo root.
function loadBrandPng(file){
 if(!fs.existsSync(file))return null;
 const b=fs.readFileSync(file),sig='89504e470d0a1a0a';
 if(b.subarray(0,8).toString('hex')!==sig)return null;
 let off=8,w=0,h=0,color=0,depth=0,idat=[];
 while(off+8<=b.length){
  const len=b.readUInt32BE(off),type=b.toString('ascii',off+4,off+8);
  const data=b.subarray(off+8,off+8+len);off+=12+len;
  if(type==='IHDR'){w=data.readUInt32BE(0);h=data.readUInt32BE(4);depth=data[8];color=data[9];if(data[12])return null;}
  else if(type==='IDAT')idat.push(data);
  else if(type==='IEND')break;
 }
 if(!w||!h||depth!==8||color!==6)return null;
 const raw=zlib.inflateSync(Buffer.concat(idat)),stride=w*4,px=Buffer.alloc(stride*h);
 let prev=Buffer.alloc(stride);
 for(let y=0;y<h;y++){
  const ft=raw[y*(stride+1)],line=raw.subarray(y*(stride+1)+1,(y+1)*(stride+1)),cur=px.subarray(y*stride,(y+1)*stride);
  for(let i=0;i<stride;i++){
   const a=i>=4?cur[i-4]:0,up=prev[i],ul=i>=4?prev[i-4]:0;let v=line[i];
   if(ft===1)v=(v+a)&255;
   else if(ft===2)v=(v+up)&255;
   else if(ft===3)v=(v+((a+up)>>1))&255;
   else if(ft===4){const p=a+up-ul,pa=Math.abs(p-a),pb=Math.abs(p-up),pc=Math.abs(p-ul);v=(v+(pa<=pb&&pa<=pc?a:pb<=pc?up:ul))&255;}
   cur[i]=v;
  }
  prev=cur;
 }
 return {w,h,px};
}
const BRAND=loadBrandPng('icon.png');
const SEGS=LUCIDE.map(segments);
const HALF=STROKE*SCALE/2;
function lineSample(segments,x,y,aa){
 let best=Infinity;
 for(let k=0;k<segments.length;k++){
  const a=segments[k],dx=a[2]-a[0],dy=a[3]-a[1];
  const l=dx*dx+dy*dy;
  let u=l?((x-a[0])*dx+(y-a[1])*dy)/l:0;
  if(u<0)u=0;else if(u>1)u=1;
  const qx=a[0]+dx*u-x,qy=a[1]+dy*u-y,d2=qx*qx+qy*qy;
  if(d2<best)best=d2;
 }
 if(best<=0)return 1;
 const cov=(HALF-Math.sqrt(best))/aa+0.5;
 return cov<=0?0:cov>=1?1:cov;
}
const out=[];
for(const size of [48,36,24,20]){
 for(let id=0;id<COUNT;id++){
  for(let y=0;y<size;y++)for(let x=0;x<size;x++){
   if(id===0 && BRAND){
    let r=0,g=0,b=0,a=0;
    for(let j=0;j<8;j++)for(let i=0;i<8;i++){
     const sx=Math.min(BRAND.w-1,Math.floor((x+(i+.5)/8)*BRAND.w/size));
     const sy=Math.min(BRAND.h-1,Math.floor((y+(j+.5)/8)*BRAND.h/size));
     const k=(sy*BRAND.w+sx)*4,p=BRAND.px,al=p[k+3];
     r+=p[k]*al;g+=p[k+1]*al;b+=p[k+2]*al;a+=al;
    }
    if(a>0)out.push(Math.round(b/a),Math.round(g/a),Math.round(r/a),Math.round(a/64));
    else out.push(0,0,0,0);
   }else if(id<11||id==21){
    let r=0,g=0,b=0,n=0;
    for(let j=0;j<4;j++)for(let i=0;i<4;i++){
     const c=artwork(id,(x+(i+.5)/4)*24/size,(y+(j+.5)/4)*24/size);
     if(c){r+=c>>16;g+=c>>8&255;b+=c&255;n++;}
    }
    out.push(Math.round(b/(n||1)),Math.round(g/(n||1)),Math.round(r/(n||1)),Math.round(255*n/16));
   }else{
    const scale=48/size;
    const cov=lineSample(SEGS[id-11],(x+.5)*scale,(y+.5)*scale,scale);
    out.push(TINT&255,(TINT>>8)&255,(TINT>>16)&255,Math.round(255*cov));
   }
  }
 }
}
fs.writeFileSync('build/icons.bin',Buffer.from(out));
