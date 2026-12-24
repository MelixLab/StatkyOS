// Lossless export of actual QEMU RGB screen dumps.
const fs=require("fs"),z=require("zlib");
function chunk(name,data){
 const b=Buffer.alloc(data.length+12);
 b.writeUInt32BE(data.length);b.write(name,4);data.copy(b,8);
 b.writeUInt32BE(z.crc32(b.subarray(4,-4)),b.length-4);return b;
}
for(const file of process.argv.slice(2)){
 const ppm=fs.readFileSync("build/"+file+".ppm");
 const [,prefix,w,h]=ppm.toString('ascii',0,50).match(/^(P6\s+(\d+)\s+(\d+)\s+255\s)/);
 const stride=w*3, rows=Buffer.alloc((stride+1)*h);
 for(let i=0;i<h;i++)ppm.copy(rows,1+i*(stride+1),prefix.length+i*stride,prefix.length+(i+1)*stride);
 const header=Buffer.from([0,0,0,0,0,0,0,0,8,2,0,0,0]);
 header.writeUInt32BE(+w);header.writeUInt32BE(+h,4);
 fs.writeFileSync("build/"+file+".png",Buffer.concat([Buffer.from("89504e470d0a1a0a","hex"),chunk("IHDR",header),chunk("IDAT",z.deflateSync(rows)),chunk("IEND",Buffer.alloc(0))]));
}
