// mkpkg.js: build a Statky .pkg container from a manifest + payload files.
// Usage: node tools/mkpkg.js <out.pkg> <manifest.txt> <src>=<name> [...]
// Container: "STATPKG1" MANIFEST <len>\n <manifest> FILE <name> <len>\n <data> END
const fs=require('fs');
const out=process.argv[2],manPath=process.argv[3];
const files=process.argv.slice(4).map(s=>{const i=s.indexOf('=');return {src:s.slice(0,i),name:s.slice(i+1)};});
if(!out||!manPath)throw Error('usage: node tools/mkpkg.js out.pkg manifest.txt src=name ...');
const man=fs.readFileSync(manPath);
const chunks=[Buffer.from('STATPKG1')];
chunks.push(Buffer.from(`MANIFEST ${man.length}\n`));chunks.push(man);
for(const f of files){
    if(!/^[A-Za-z0-9.-]{1,27}$/.test(f.name))throw Error('bad payload name '+f.name);
    const d=fs.readFileSync(f.src);
    if(d.length>512*1024)throw Error('file too big '+f.name);
    chunks.push(Buffer.from(`FILE ${f.name} ${d.length}\n`));chunks.push(d);
}
chunks.push(Buffer.from('END\n'));
fs.writeFileSync(out,Buffer.concat(chunks));
console.log(`${out}: ${Buffer.concat(chunks).length} bytes, ${files.length} files`);
