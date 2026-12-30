// Build a minimal i386 PE32 console executable that imports three Win32 APIs.
// Used by the self-test image: no compiler or Windows SDK required.
// Imports: GetStdHandle(-11), WriteFile(h,"Hello from Win32 PE!\r\n",len,&w,0),
// ExitProcess(0). Output: build/win-hello.exe.
const fs=require('fs');
const BASE=0x04000000;
const fileAlign=0x200, sectAlign=0x1000;
const textRva=0x1000, idataRva=0x2000, dataRva=0x3000, sizeImage=0x4000;
const msg=Buffer.from('Hello from Win32 PE!\r\n','ascii');
const msgRva=dataRva+0x10, writtenRva=dataRva;
const names=['GetStdHandle','WriteFile','ExitProcess'];
const dll='KERNEL32.dll';
// .idata layout
let p=0;
const descOff=0, intOff=0x30, iatOff=0x50, strOff=0x70;
let cur=strOff;
const nameOff={};
for(const n of names){nameOff[n]=cur; cur+=2+n.length+1; if(cur&1)cur++;}
const dllOff=cur; const dllRva=idataRva+cur; cur+=dll.length+1; if(cur&1)cur++;
const idataSize=(cur+15)&~15;
const idata=Buffer.alloc(idataSize);
// import descriptor
idata.writeUInt32LE(idataRva+intOff,descOff+0);
idata.writeUInt32LE(dllRva,descOff+12);
idata.writeUInt32LE(idataRva+iatOff,descOff+16);
names.forEach((n,i)=>{
    const rva=idataRva+nameOff[n];
    idata.writeUInt32LE(rva,intOff+i*4);
    idata.writeUInt32LE(rva,iatOff+i*4);
    idata.writeUInt16LE(0, nameOff[n]);
    idata.write(n, nameOff[n]+2, 'ascii');
});
idata.write(dll, dllOff, 'ascii');
// .text machine code
const code=[];
const iatVa=n=>BASE+idataRva+iatOff+names.indexOf(n)*4;
const imm32=v=>{code.push(v&255,(v>>8)&255,(v>>16)&255,(v>>24)&255);};
const push32=v=>{code.push(0x68);imm32(v);};
const callIat=n=>{code.push(0xFF,0x15);imm32(iatVa(n));};
code.push(0x6A,0xF5);            // push -11 (STD_OUTPUT_HANDLE)
callIat('GetStdHandle');         // eax = handle
push32(0);                       // lpOverlapped
push32(BASE+writtenRva);         // lpNumberOfBytesWritten
push32(msg.length);              // nNumberOfBytesToWrite
push32(BASE+msgRva);             // lpBuffer
code.push(0x50);                 // hFile = eax
callIat('WriteFile');
push32(0);                       // exit code 0
callIat('ExitProcess');
code.push(0xCC,0xC3);
const text=Buffer.from(code);
const data=Buffer.alloc(0x200);
data.write(msg.toString('ascii'),0x10,'ascii');
// Build PE image
const headers=Buffer.alloc(0x200);
headers.write('MZ',0,2,'ascii');
headers.writeUInt32LE(0x80,0x3c);
headers.write('PE\0\0',0x80,4,'ascii');
const coff=0x84, opt=coff+20;
headers.writeUInt16LE(0x14c,coff+0);       // i386
headers.writeUInt16LE(3,coff+2);           // sections
headers.writeUInt16LE(0xE0,coff+16);       // optional header size
headers.writeUInt16LE(0x0102,coff+18);     // executable | 32-bit
headers.writeUInt16LE(0x10b,opt+0);        // PE32
headers.writeUInt32LE(0x1000,opt+4);       // SizeOfCode
headers.writeUInt32LE(0x1000,opt+8);       // SizeOfInitializedData
headers.writeUInt32LE(textRva,opt+16);     // entry RVA
headers.writeUInt32LE(textRva,opt+20);     // BaseOfCode
headers.writeUInt32LE(idataRva,opt+24);    // BaseOfData
headers.writeUInt32LE(BASE,opt+28);        // ImageBase
headers.writeUInt32LE(sectAlign,opt+32);
headers.writeUInt32LE(fileAlign,opt+36);
headers.writeUInt16LE(6,opt+40);headers.writeUInt16LE(0,opt+42);
headers.writeUInt16LE(6,opt+44);headers.writeUInt16LE(0,opt+46);
headers.writeUInt32LE(sizeImage,opt+56);
headers.writeUInt32LE(0x200,opt+60);       // SizeOfHeaders
headers.writeUInt16LE(3,opt+68);           // console subsystem
headers.writeUInt32LE(0x100000,opt+72);headers.writeUInt32LE(0x1000,opt+76);
headers.writeUInt32LE(0x100000,opt+80);headers.writeUInt32LE(0x1000,opt+84);
headers.writeUInt32LE(16,opt+92);          // NumberOfRvaAndSizes
// import data directory (index 1 at opt+96+8)
headers.writeUInt32LE(idataRva,opt+96+8);
headers.writeUInt32LE(idataSize,opt+96+12);
const sh=opt+0xE0;
function section(i,name,rva,rawPtr,rawSize,chars){
    const off=sh+i*40;
    headers.write(name,off,8,'ascii');
    headers.writeUInt32LE(rawSize<0x1000?0x1000:rawSize,off+8);
    headers.writeUInt32LE(rva,off+12);
    headers.writeUInt32LE(rawSize,off+16);
    headers.writeUInt32LE(rawPtr,off+20);
    headers.writeUInt32LE(chars,off+36);
}
section(0,'.text',textRva,0x200,0x200,0x60000020);
section(1,'.idata',idataRva,0x400,0x200,0xC0000040);
section(2,'.data',dataRva,0x600,0x200,0xC0000040);
const out=Buffer.alloc(0x800);
headers.copy(out,0);
text.copy(out,0x200);
idata.copy(out,0x400);
data.copy(out,0x600);
fs.mkdirSync('build',{recursive:true});
fs.writeFileSync('build/win-hello.exe',out);
console.log('build/win-hello.exe',out.length,'bytes');
