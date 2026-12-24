// Original 48-unit vector artwork. Rasterize each output size independently.
const fs=require('fs'),out=[];
function grad(a,b,t){
 t=Math.max(0,Math.min(1,t));
 let col=0;
 for(let k=0;k<=16;k+=8)col|=Math.round(((a>>k)&255)*(1-t)+((b>>k)&255)*t)<<k;
 return col;
}
function sample(id,x,y){
 function rr(a,b,w,h,r){
  const dx=Math.max(a+r-x,x-a-w+r,0),dy=Math.max(b+r-y,y-b-h+r,0);
  return dx*dx+dy*dy<=r*r;
 }
 function poly(...pts){
  let inside=false;
  for(let i=0,j=pts.length-2;i<pts.length;j=i,i+=2)
   if((pts[i+1]>y)!=(pts[j+1]>y) && x<(pts[j]-pts[i])*(y-pts[i+1])/(pts[j+1]-pts[i+1])+pts[i])inside=!inside;
  return inside;
 }
 function path(r,...pts){
  for(let i=2;i<pts.length;i+=2){
   let a=pts[i-2],b=pts[i-1],u=pts[i]-a,v=pts[i+1]-b;
   let t=Math.max(0,Math.min(1,((x-a)*u+(y-b)*v)/(u*u+v*v)));
   if((x-a-u*t)**2+(y-b-v*t)**2<=r*r)return true;
  }return false;
 }
 if(id===3){
  let c=0;
  if(rr(1,7,22,30,5)||rr(3,12,44,29,5)||poly(16,7,21,7,28,13,16,13))c=0x1b64dc;
  if(rr(4,14,40,20,3))c=0xc2eaff;
  if(rr(5,16,38,20,2))c=0xffffff;
  if(rr(1,18,46,24,5))c=grad(0x75d9ff,0x1879fa,(y-18)/24);
  return c;
 }
 if(id===2){
  let c=0;
  if(rr(4,2,36,44,8))c=grad(0xfff6bd,0xffbb32,y/45);
  if(rr(9,9,26,29,3))c=0xfffef6;
  if(rr(13,15,18,2,1)||rr(13,21,14,2,1)||rr(13,27,10,2,1))c=0xe5bd66;
  if(poly(19,42,21,34,39,14,46,20,27,40))c=0x533797;
  if(poly(21,34,39,14,46,20,27,40))c=grad(0xb998ff,0x5c44d6,(x+y-53)/12);
  if(poly(19,42,21,34,27,40))c=x-y< -19?0x342559:0xffe0bc;
  if(path(4.4,41,18,42,17))c=0x7654f2;
  return c;
 }
 if(!rr(1,1,46,46,12))return 0;
 if(id===0){
  let c=grad(0x878eff,0x4332ca,(y+x*0.35)/58);
  for(let n=2;n>=0;n--){let b=8+n*8;if(poly(6,b+8,24,b,42,b+8,24,b+16))c=[0xffffff,0xb3cfff,0x84a0ff][n];}return c;
 }
 if(id===1){
  // Porcelain instrument face, blue glass rim and raised gradient columns.
  let c=grad(0xc5edff,0x4c7be6,(y+x*.16)/51);
  if(rr(2,1,44,43,11))c=grad(0xffffff,0xc4e1ff,y/44);
  if(rr(4,4,40,37,9))c=grad(0xe8f6ff,0xffffff,y/42);
  for(const [a,b,tone,base] of [[8,23,0x6de9fa,0x1696db],[19,10,0x7296ff,0x3147dc],[30,16,0xb992ff,0x703de1]]){
   if(rr(a+1,b+2,9,37-b,3))c=0xc1d3f7;
   if(rr(a,b,9,36-b,3))c=grad(tone,base,(.35*(x-a)/9+.75*(y-b)/(36-b)));
   if(rr(a+1.3,b+1.5,6.2,1.5,.75))c=grad(tone,0xffffff,.55);
  }
  return c;
 }
 if(id===7){
  let c=0;
  if(rr(2,7,44,35,7))c=grad(0xb5c6d8,0x596d8b,y/45);
  if(rr(2,6,44,28,6))c=grad(0xf4fbff,0xb7cfe9,(x+y)/78);
  if(rr(8,36,17,2,1))c=0xe2ecff;
  if(rr(36,35,5,4,2))c=0x56ffbe;
  if(rr(18,12,12,12,5))c=0x92afce;
  if(rr(21,15,6,6,3))c=0xe6f3ff;
  return c;
 }
 if(id===4){
  let c=grad(0x7a81ff,0xffbd97,y/36);
  if((x-32)**2+(y-15)**2<28)c=0xfff2c7;
  if(y>21+Math.abs(x-15)*0.55)c=0x9366d9;
  if(y>26+Math.abs(x-37)*0.38)c=0x5445b8;
  if(y>33+Math.abs(x-12)*0.27)c=0x313278;
  return c;
 }
 if(id===5){
  let c=grad(0xe5eeff,0xbfd2ff,y/48);
  if(rr(10,6,28,36,4))c=0xffffff;
  if(rr(15,15,17,3,1)||rr(15,22,17,3,1)||rr(15,29,11,3,1))c=0x698ced;
  return c;
 }
 if(id===8){
  let c=grad(0xa9bcff,0x5450d8,(y+x*0.35)/58);
  for(const [yy,kx] of [[13,18],[24,32],[35,19]]){
   if(rr(8,yy,32,4,2))c=0xeef3ff;
   if((x-kx)**2+(y-yy)**2<=42)c=0xffffff;
   if((x-kx)**2+(y-yy)**2<=15)c=0x4c7be6;
  }
  return c;
 }
 if(id===9){
  let c=grad(0xbef3ea,0x1f9d97,(y+x*0.3)/58);
  if(rr(8,5,32,12,3))c=0x16323f;
  if(rr(11,9,22,4,1))c=0x7ef7e4;
  for(const yy of [23,32,41])for(const xx of [10,20,30]){
   if(rr(xx,yy,9,6,2))c=yy===23?0xffffff:0xd7fff8;
  }
  return c;
 }
 let c=grad(0x8195b7,0x3a506e,y/48);
 if(rr(12,12,24,24,5))c=0xe5f1ff;
 if(rr(16,16,16,16,3))c=0x5d7192;
 for(let k=16;k<=32;k+=8)if(rr(k-1,7,2,34,1)&& (y<12||y>36)||rr(7,k-1,34,2,1)&&(x<12||x>36))c=0xe5f1ff;
 return c;
}
for(const size of [48,36,24,20])for(let id=0;id<10;id++){
 for(let y=0;y<size;y++)for(let x=0;x<size;x++){
  let r=0,g=0,b=0,n=0;
  for(let j=0;j<6;j++)for(let i=0;i<6;i++){
   const c=sample(id,(x+(i+.5)/6)*48/size,(y+(j+.5)/6)*48/size);
   if(c){r+=c>>16;g+=c>>8&255;b+=c&255;n++;}
  }
  out.push(Math.round(b/n)||0,Math.round(g/n)||0,Math.round(r/n)||0,Math.round(255*n/36));
 }
}
fs.writeFileSync('build/icons.bin',Buffer.from(out));
