// mkfs.js: create a raw IDE disk with an MBR partition holding a StatFS volume.
// Usage: node tools/mkfs.js <out.img> <sizeMB> [srcPath=/dest/path ...]
const fs=require('fs');
const out=process.argv[2],sizeMB=Number(process.argv[3]);
const files=process.argv.slice(4).map(s=>{const i=s.indexOf('=');return {src:s.slice(0,i),dest:s.slice(i+1)};});
const SECTOR=512,INODES=256,INODE_BLOCKS=26,INODE_SIZE=48;
const totalSec=sizeMB*1024*2;
const partStart=2048,partSec=totalSec-partStart,blocks=partSec;
const bitmapBlocks=Math.ceil(blocks/(SECTOR*8));
const inodeStart=1,bitmapStart=inodeStart+INODE_BLOCKS,dataStart=bitmapStart+bitmapBlocks;
if(dataStart>=blocks)throw Error('disk too small');
const img=Buffer.alloc(totalSec*SECTOR);
// MBR partition entry 0
img[446+4]=0x7a;
img.writeUInt32LE(partStart,446+8);img.writeUInt32LE(partSec,446+12);
img[510]=0x55;img[511]=0xaa;
const base=partStart*SECTOR;
// Superblock
const sb=Buffer.alloc(SECTOR);
sb.write('STATFS01',0,'ascii');
sb.writeUInt32LE(1,8);            // version
sb.writeUInt32LE(blocks,12);
sb.writeUInt32LE(inodeStart,16);
sb.writeUInt32LE(INODE_BLOCKS,20);
sb.writeUInt32LE(bitmapStart,24);
sb.writeUInt32LE(bitmapBlocks,28);
sb.writeUInt32LE(dataStart,32);
sb.writeUInt32LE(INODES,36);
sb.copy(img,base);
// Bitmap
const bitmap=Buffer.alloc(bitmapBlocks*SECTOR);
for(let b=0;b<dataStart;b++)bitmap[b>>3]|=1<<(b&7);
// Inodes
const inodes=new Array(INODES).fill(null);
function mk(name,type,parent){return {name,type,parent,size:0,first:0,blocks:0};}
inodes[0]=mk('/',2,0);
inodes[0].name='';inodes[0].parent=0;
let nextFree=1;
function findDir(path){
    // returns inode index of a directory path
    const parts=path.split('/').filter(Boolean);
    let cur=0;
    for(const part of parts){
        let found=-1;
        for(let i=1;i<INODES;i++){
            const n=inodes[i];
            if(n && n.type===2 && n.parent===cur && n.name===part){found=i;break;}
        }
        if(found<0){
            if(nextFree>=INODES)throw Error('inode limit');
            const idx=nextFree++;
            inodes[idx]=mk(part,2,cur);
            found=idx;
        }
        cur=found;
    }
    return cur;
}
function allocBlocks(n){
    if(!n)return 0;
    let run=0,start=0;
    for(let b=dataStart;b<blocks;b++){
        if(!((bitmap[b>>3]>>(b&7))&1)){if(!run)start=b;if(++run===n){
            for(let k=start;k<start+n;k++)bitmap[k>>3]|=1<<(k&7);
            return start;
        }}else run=0;
    }
    throw Error('no space for '+n+' blocks');
}
for(const f of files){
    const data=fs.readFileSync(f.src);
    const slash=f.dest.lastIndexOf('/');
    const dir=f.dest.slice(0,slash)||'/';
    const name=f.dest.slice(slash+1);
    const parent=findDir(dir);
    for(let i=1;i<INODES;i++)if(inodes[i] && inodes[i].parent===parent && inodes[i].name===name)throw Error('duplicate '+f.dest);
    if(nextFree>=INODES)throw Error('inode limit');
    const idx=nextFree++;
    const n=inodes[idx]=mk(name,1,parent);
    n.size=data.length;n.blocks=Math.ceil(data.length/SECTOR);n.first=allocBlocks(n.blocks);
    data.copy(img,base+n.first*SECTOR);
}
// Serialize inodes at 10 per sector
for(let i=0;i<INODES;i++){
    const n=inodes[i];if(!n)continue;
    const off=base+inodeStart*SECTOR+(i/10|0)*SECTOR+(i%10)*INODE_SIZE;
    img.write(n.name,off,27,'ascii');img[off+27]=0;
    img.writeUInt32LE(n.size,off+28);
    img.writeUInt32LE(n.first,off+32);
    img.writeUInt32LE(n.blocks,off+36);
    img.writeUInt16LE(n.parent,off+40);
    img.writeUInt16LE(0x494e,off+42);
    img[off+44]=n.type;
}
bitmap.copy(img,base+bitmapStart*SECTOR);
fs.writeFileSync(out,img);
const used=files.reduce((a,f)=>a+fs.statSync(f.src).size,0);
console.log(`${out}: ${sizeMB} MiB, partition @${partStart}+${partSec}, data blocks ${dataStart}..${blocks}, ${files.length} files (${used} bytes)`);
