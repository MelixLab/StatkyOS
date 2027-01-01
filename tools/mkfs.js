// mkfs.js: write a StatFS volume into a raw disk image.
// Usage: node tools/mkfs.js <out.img> <volumeMB> [--mbr=<partitionStartSector>] [src=/dest ...]
// Volume layout: superblock | inode table (26 blocks) | block bitmap | data blocks.
const fs=require('fs');
const out=process.argv[2];
const sizeMB=Number(process.argv[3]);
let args=process.argv.slice(4);
let partStart=0;
const flag=args.findIndex(a=>a.startsWith('--mbr='));
if(flag>=0){partStart=Number(args[flag].slice(6));args.splice(flag,1);}
const files=args.map(s=>{const i=s.indexOf('=');if(i<0)throw Error('bad mapping '+s);return {src:s.slice(0,i),dest:s.slice(i+1)};});
const SECTOR=512,INODES=512,INODE_BLOCKS=52,INODE_SIZE=48,TYPE_FILE=1,TYPE_DIR=2;
const blocks=sizeMB*2048;
const totalSec=partStart+blocks;
const bitmapBlocks=Math.ceil(blocks/(SECTOR*8));
const inodeStart=1,bitmapStart=inodeStart+INODE_BLOCKS,dataStart=bitmapStart+bitmapBlocks;
if(partStart&&partStart<64)throw Error('partition start must be at least 64 sectors');
if(dataStart>=blocks)throw Error('volume too small');
const img=Buffer.alloc(totalSec*SECTOR);
if(partStart){
    img[446+4]=0x7a;
    img.writeUInt32LE(partStart,446+8);
    img.writeUInt32LE(blocks,446+12);
    img[510]=0x55;img[511]=0xaa;
}
const base=partStart*SECTOR;
const sb=Buffer.alloc(SECTOR);
sb.write('STATFS01',0,'ascii');
sb.writeUInt32LE(1,8);
sb.writeUInt32LE(blocks,12);
sb.writeUInt32LE(inodeStart,16);
sb.writeUInt32LE(INODE_BLOCKS,20);
sb.writeUInt32LE(bitmapStart,24);
sb.writeUInt32LE(bitmapBlocks,28);
sb.writeUInt32LE(dataStart,32);
sb.writeUInt32LE(INODES,36);
sb.copy(img,base);
const bitmap=Buffer.alloc(bitmapBlocks*SECTOR);
for(let b=0;b<dataStart;b++)bitmap[b>>3]|=1<<(b&7);
const inodes=new Array(INODES).fill(null);
let nextFree=1;
inodes[0]={name:'',type:TYPE_DIR,parent:0,size:0,first:0,blocks:0};
function findDir(path){
    const parts=path.split('/').filter(Boolean);
    let cur=0;
    for(const part of parts){
        let found=-1;
        for(let i=1;i<INODES;i++){
            const n=inodes[i];
            if(n&&n.type===TYPE_DIR&&n.parent===cur&&n.name===part){found=i;break;}
        }
        if(found<0){
            if(nextFree>=INODES)throw Error('inode limit');
            found=nextFree++;
            inodes[found]={name:part,type:TYPE_DIR,parent:cur,size:0,first:0,blocks:0};
        }
        cur=found;
    }
    return cur;
}
function allocBlocks(n){
    if(!n)return 0;
    let run=0,start=0;
    for(let b=dataStart;b<blocks;b++){
        if(!((bitmap[b>>3]>>(b&7))&1)){
            if(!run)start=b;
            if(++run===n){
                for(let k=start;k<start+n;k++)bitmap[k>>3]|=1<<(k&7);
                return start;
            }
        }else run=0;
    }
    throw Error('out of space for '+n+' blocks');
}
for(const f of files){
    const data=fs.readFileSync(f.src);
    const slash=f.dest.lastIndexOf('/');
    const parent=findDir(slash<=0?'/':f.dest.slice(0,slash));
    const name=f.dest.slice(slash+1);
    for(let i=1;i<INODES;i++)
        if(inodes[i]&&inodes[i].parent===parent&&inodes[i].name===name)throw Error('duplicate '+f.dest);
    if(nextFree>=INODES)throw Error('inode limit');
    const idx=nextFree++;
    const n=inodes[idx]={name,type:TYPE_FILE,parent,size:data.length,blocks:Math.ceil(data.length/SECTOR),first:0};
    n.first=allocBlocks(n.blocks);
    data.copy(img,base+n.first*SECTOR);
}
for(let i=0;i<INODES;i++){
    const n=inodes[i];
    if(!n)continue;
    const off=base+inodeStart*SECTOR+Math.floor(i/10)*SECTOR+(i%10)*INODE_SIZE;
    // StatFS inode names are UTF-8 (the kernel and user fs_create both use
    // UTF-8); packing with 'ascii' corrupted Chinese file names like 右键安装.inf.
    const nameBuf=Buffer.from(n.name,'utf8');
    if(nameBuf.length>27)throw Error('file name too long: '+n.name);
    nameBuf.copy(img,off,0,Math.min(27,nameBuf.length));
    img[off+27]=0;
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
console.log(`${out}: ${blocks} blocks @${partStart}, data ${dataStart}..${blocks}, ${files.length} files, ${used} bytes`);
