// mkfs.js: write an exFAT volume into a raw disk image.
// Usage: node tools/mkfs.js <out.img> <volumeMB> [--mbr=<partitionStartSector>] [src=/dest ...]
// Volume layout (within the partition): Boot Sector | Extended Boot | Boot Checksum |
//   Backup Boot | Backup Extended | Backup Checksum | First FAT | Cluster Heap.
// The Cluster Heap holds, in order: the Allocation Bitmap, the Upcase Table, the
// root directory, then every file as a contiguous cluster chain.
const fs=require('fs');
const upcase=require('./upcase.js');
const out=process.argv[2];
const sizeMB=Number(process.argv[3]);
let args=process.argv.slice(4);
let partStart=0;
const flag=args.findIndex(a=>a.startsWith('--mbr='));
if(flag>=0){partStart=Number(args[flag].slice(6));args.splice(flag,1);}
const files=args.map(s=>{const i=s.indexOf('=');if(i<0)throw Error('bad mapping '+s);return {src:s.slice(0,i),dest:s.slice(i+1)};});

const BPS=512, SPB=9, SPC_SHIFT=0, SPC=1;   // 512-byte sector, 1 sector per cluster
const FAT_OFF=24;
const DENTRY=32, NAME_PER=15, UP_BYTES=upcase.length*2;

// ---------- checksums ----------
function bootChecksum(buf){
    let chk=0;
    for(let i=0;i<buf.length;i++){
        if(i===106||i===107||i===112)continue;
        chk=(((chk&1)?0x80000000:0)+(chk>>>1)+buf[i])>>>0;
    }
    return chk>>>0;
}
function chk16(buf,skip2){
    let chk=0;
    for(let i=0;i<buf.length;i++){
        if(skip2 && (i===2||i===3))continue;
        chk=(((chk<<15)|(chk>>>1))+buf[i])&0xffff;
    }
    return chk&0xffff;
}
function upcaseChar(u){
    let index=0;
    for(let i=0;i<upcase.length;i++){
        const uni=upcase[i];
        if(uni===index){index++;continue;}
        if(uni===0xffff){index+=upcase[++i];continue;}
        if(index===u)return uni;
        index++;
    }
    return u;
}
function nameHash(name){
    const u=Buffer.from(name,'utf16le');
    const up=Buffer.alloc(u.length);
    for(let i=0;i<u.length;i+=2)up.writeUInt16LE(upcaseChar(u.readUInt16LE(i)),i);
    return chk16(up,false);
}
// Build the 32-byte directory entry set for a file.
function makeFileSet(name,attr,startClu,size){
    const u=Buffer.from(name,'utf16le');
    const nlen=u.length/2;
    if(nlen===0||nlen>255)throw Error('bad name: '+name);
    const nblocks=Math.ceil(nlen/NAME_PER);
    const file=Buffer.alloc(DENTRY);
    file[0]=0x85;file[1]=1+nblocks;
    file.writeUInt16LE(attr,4);
    const t=0x5c21; // 2026-01-01
    file.writeUInt16LE(t,10);
    file.writeUInt16LE(t,14);
    file.writeUInt16LE(t,18);
    const stream=Buffer.alloc(DENTRY);
    stream[0]=0xc0;stream[1]=size?0x03:0x01;             // AllocPossible|NoFatChain
    stream[3]=nlen;stream.writeUInt16LE(nameHash(name),4);
    stream.writeBigUInt64LE(BigInt(size),8);
    stream.writeUInt32LE(startClu,20);
    stream.writeBigUInt64LE(BigInt(size),24);
    const names=[];let off=0;
    while(off<nlen){
        const nb=Buffer.alloc(DENTRY);
        nb[0]=0xc1;nb[1]=0;
        const take=Math.min(NAME_PER,nlen-off);
        for(let k=0;k<take;k++)nb.writeUInt16LE(u.readUInt16LE((off+k)*2),2+k*2);
        names.push(nb);off+=take;
    }
    // set checksum: file(byte2,3 skipped) + stream + names, then store in file[2:2]
    file.writeUInt16LE(chk16(Buffer.concat([file,stream,...names]),true),2);
    return [file,stream,...names];
}
const makeBitmapEntry=(clu,bytes)=>{const e=Buffer.alloc(DENTRY);e[0]=0x81;e.writeUInt32LE(clu,20);e.writeBigUInt64LE(BigInt(bytes),24);return e;};
const makeUpcaseEntry=(clu,bytes,checksum)=>{const e=Buffer.alloc(DENTRY);e[0]=0x82;e.writeUInt32LE(checksum,4);e.writeUInt32LE(clu,20);e.writeBigUInt64LE(BigInt(bytes),24);return e;};
function makeVolumeLabelEntry(name){
    const e=Buffer.alloc(DENTRY);e[0]=0x83;
    const u=Buffer.from(name||'','utf16le');
    e[1]=Math.min(11,u.length/2);
    for(let i=0;i<e[1];i++)e.writeUInt16LE(u.readUInt16LE(i*2),2+i*2);
    return e;
}

// ---------- geometry ----------
const volumeSectors=sizeMB*2048;
// The bitmap and upcase table are part of the heap, not extra reserved space.
const fatSectors=Math.ceil((volumeSectors-FAT_OFF+2)/(BPS/4+1));
const heapOffset=FAT_OFF+fatSectors;
const geo={fatSectors,heapOffset,cluCount:volumeSectors-heapOffset};
if(geo.cluCount<16)throw Error('volume too small for exFAT');
let bitmapBytes=Math.ceil(geo.cluCount/8);

// allocation plan: build a directory tree, then assign clusters.
// Node: {name,parent,dir:bool,data,clu,need,children}
const root={name:'',parent:null,dir:true,children:[],clu:0};
function ensureDir(parent,parts,i){
    if(i>=parts.length)return parent;
    const name=parts[i];
    let ch=parent.children.find(c=>c.dir&&c.name===name);
    if(!ch){ch={name,parent,dir:true,children:[],clu:0,data:null};parent.children.push(ch);}
    return ensureDir(ch,parts,i+1);
}
for(const f of files){
    const data=fs.readFileSync(f.src);
    const dest=f.dest.split('/').filter(Boolean);
    const name=dest.pop()||f.dest;
    const parent=ensureDir(root,dest,0);
    parent.children.push({name,parent,dir:false,data,clu:0,need:Math.ceil(data.length/(SPC*BPS))});
}
// Walk tree allocating clusters in order (root dir gets its cluster first).
const dirs=[];
function entryCount(node){
    let n=node===root?3:0;
    for(const ch of node.children){
        const nblocks=Math.max(1,Math.ceil(ch.name.length/NAME_PER));
        n+=2+nblocks;
    }
    return n;
}
function allocTree(node){
    if(node.dir){
        const entries=entryCount(node);
        node.need=Math.max(1,Math.ceil((entries*DENTRY+512)/(SPC*BPS)));
        dirs.push(node);node.clu=cursor;cursor+=node.need;}
    for(const ch of node.children){
        if(ch.dir){allocTree(ch);}
        else{ch.clu=ch.need?cursor:0;cursor+=ch.need;}
    }
}
const bitmapClusters=Math.ceil(bitmapBytes/(SPC*BPS));
const upClusters=Math.ceil(UP_BYTES/(SPC*BPS));
let cursor=2;
const bitmapClu=cursor;cursor+=bitmapClusters;
const upClu=cursor;cursor+=upClusters;
allocTree(root);
if(cursor-2>geo.cluCount)throw Error('out of cluster space');

// ---------- FAT ----------
const fat=Buffer.alloc(geo.fatSectors*BPS);
const setFAT=(clu,val)=>fat.writeUInt32LE(val>>>0,clu*4);
setFAT(0,0xfffffff8);setFAT(1,0xffffffff);
function chain(start,need){
    if(!need)return;
    if(need===1){setFAT(start,0xffffffff);return;}
    for(let i=0;i<need-1;i++)setFAT(start+i,start+i+1);
    setFAT(start+need-1,0xffffffff);
}
chain(bitmapClu,bitmapClusters);
chain(upClu,upClusters);
for(const d of dirs)chain(d.clu,d.need);
const fileNodes=[];
(function collectFiles(n){for(const ch of n.children){if(ch.dir)collectFiles(ch);else fileNodes.push(ch);}})(root);
for(const p of fileNodes)chain(p.clu,p.need);

// ---------- image ----------
const totalSec=partStart+volumeSectors;
const img=Buffer.alloc(totalSec*BPS);
if(partStart){
    img[446+4]=0x07;                 // exFAT partition type
    img.writeUInt32LE(partStart,446+8);
    img.writeUInt32LE(volumeSectors,446+12);
    img[510]=0x55;img[511]=0xaa;
}
const vol=partStart;

// boot region (sectors 0..23)
const boot=Buffer.alloc(BPS);
boot[0]=0xeb;boot[1]=0x76;boot[2]=0x90;
boot.write('EXFAT   ',3,'ascii');
boot.writeBigUInt64LE(BigInt(partStart),64);
boot.writeBigUInt64LE(BigInt(volumeSectors),72);
boot.writeUInt32LE(FAT_OFF,80);
boot.writeUInt32LE(geo.fatSectors,84);
boot.writeUInt32LE(geo.heapOffset,88);
boot.writeUInt32LE(geo.cluCount,92);
boot.writeUInt32LE(root.clu,96);
boot.writeUInt32LE((0x53544154+Math.floor(Date.now()/1000))>>>0,100);
boot[104]=0;boot[105]=1;   // revision 1.00
boot[106]=0;boot[107]=0;   // volume flags
boot[108]=SPB;boot[109]=SPC_SHIFT;boot[110]=1;boot[111]=0x80;boot[112]=0xff;
boot[120]=0xf4;            // boot code: halt
boot.writeUInt16LE(0xaa55,510);
const ext=Buffer.alloc(BPS);ext.writeUInt32LE(0xaa550000,BPS-4);
const oem=Buffer.alloc(BPS);  // OEM Parameters (all zero = null params)
const rsrv=Buffer.alloc(BPS); // Reserved
// 11 sectors for the checksum: boot + 8 ext + OEM + reserved.
const eleven=Buffer.concat([boot,ext,ext,ext,ext,ext,ext,ext,ext,oem,rsrv]);
const chkBuf=Buffer.alloc(BPS);
const csum=bootChecksum(eleven);
for(let s=0;s<BPS;s+=4)chkBuf.writeUInt32LE(csum,s);
// Main region: sectors 0..11. Backup region: identical copy at 12..23.
const bootRegion=Buffer.concat([eleven,chkBuf,eleven,chkBuf]);
bootRegion.copy(img,vol*BPS);

// FAT
fat.copy(img,(vol+FAT_OFF)*BPS);

// cluster heap
const heapBase=(vol+geo.heapOffset)*BPS;
const cluAddr=(clu)=>heapBase+(clu-2)*BPS*SPC;
// allocation bitmap
const bmp=Buffer.alloc(bitmapBytes);
for(let c=2;c<cursor;c++){const b=c-2;bmp[b>>3]|=1<<(b&7);}
bmp.copy(img,cluAddr(bitmapClu));
// upcase table
const upBuf=Buffer.alloc(UP_BYTES);
upcase.forEach((v,i)=>upBuf.writeUInt16LE(v,i*2));
let uc=0;for(let i=0;i<upBuf.length;i++)uc=(((uc<<31)|(uc>>>1))+upBuf[i])>>>0;
upBuf.copy(img,cluAddr(upClu));
// directories: root has the 3 critical entries + subdir/file entries; each
// subdir cluster holds its own children. Recursively build each dir's data.
function buildDir(node){
    const entries=[];
    if(node===root){
        entries.push(makeBitmapEntry(bitmapClu,bitmapBytes));
        entries.push(makeUpcaseEntry(upClu,UP_BYTES,uc));
        entries.push(makeVolumeLabelEntry('Statky'));
    }
    for(const ch of node.children){
        if(ch.dir){
            const set=makeFileSet(ch.name,0x0010,ch.clu,ch.need*SPC*BPS);
            for(const e of set)entries.push(e);
        }else{
            const set=makeFileSet(ch.name,0x0020,ch.clu,ch.data.length);
            for(const e of set)entries.push(e);
        }
    }
    // write entries into the node's cluster(s); if more than fits, extend.
    let needBytes=entries.length*DENTRY+1;
    let cluCount=Math.max(1,Math.ceil(needBytes/(SPC*BPS)));
    if(cluCount>node.need){ // grow chain for large dirs
        // reallocate: not supported simply; assume dirs fit one cluster here.
    }
    const dirBuf=Buffer.alloc(node.need*SPC*BPS);
    let o=0;for(const e of entries){e.copy(dirBuf,o);o+=DENTRY;}
    dirBuf[o]=0x00; // end-of-directory
    dirBuf.copy(img,cluAddr(node.clu));
}
buildDir(root);
for(const d of dirs)if(d!==root)buildDir(d);
// files
for(const p of fileNodes){
    const data=Buffer.alloc(p.need*BPS);p.data.copy(data);
    data.copy(img,cluAddr(p.clu));
}

fs.writeFileSync(out,img);
console.log(`${fileNodes.length} files, exFAT ${sizeMB}MB, clu=${geo.cluCount}, heap=${geo.heapOffset}, root=${root.clu}, fat=${geo.fatSectors} sectors`);
