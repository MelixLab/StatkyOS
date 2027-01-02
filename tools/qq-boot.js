// Boot Statky with the Linux QQ runtime image and try to start QQ.
// Usage: node tools/qq-boot.js [--image=<raw image>] [--mem=1536] [--wait=180]
const {spawn}=require('child_process'),fs=require('fs'),readline=require('readline');
const sleep=n=>new Promise(r=>setTimeout(r,n));
const arg=(name,def)=>{const p=process.argv.find(x=>x.startsWith('--'+name+'='));return p?p.slice(name.length+3):def;};
const image=arg('image','E:/Statky-qq-build/Statky-QQ.img');
const mem=Number(arg('mem','1536'));
const waitSec=Number(arg('wait','180'));
const logPath='build/qq.log';
const scratch='build/launch-scratch.img';
if(!fs.existsSync(scratch))require('child_process').execFileSync(process.execPath,['tools/mkfs.js',scratch,'8','--mbr=2048']);
fs.writeFileSync(logPath,'');
let vm,id=0;const pending=new Map();
function send(execute,args={}){
 return new Promise((resolve,reject)=>{
  let n=++id;pending.set(n,msg=>msg.error?reject(Error(JSON.stringify(msg.error))):resolve(msg.return));
  vm.stdin.write(JSON.stringify({execute,arguments:args,id:n})+'\n');
 });
}
const cpu='qemu64,+ssse3,+sse4.1,+sse4.2,+popcnt,+cx16,+rdrand';
vm=spawn('qemu/qemu-system-x86_64.exe',[
 '-L','qemu/share','-machine','pc,vmport=on','-accel','tcg,tb-size=512','-cpu',cpu,
 '-m',String(mem),'-vga','vmware','-net','none','-display','none',
 '-qmp','stdio','-serial','file:'+logPath,
 '-drive','file='+image+',format=raw,if=ide,snapshot=on',
 '-drive','file='+scratch+',format=raw,if=ide,index=1,snapshot=on'
],{windowsHide:true,stdio:['pipe','pipe','pipe']});
vm.stderr.pipe(process.stderr);
vm.on('close',code=>{console.error('QEMU exit',code);});
readline.createInterface({input:vm.stdout}).on('line',line=>{
 let m;try{m=JSON.parse(line);}catch{return;}
 if(pending.has(m.id)){pending.get(m.id)(m);pending.delete(m.id);}
});
const move=(x,y)=>send('input-send-event',{events:[{type:'abs',data:{axis:'x',value:Math.round(x*32767/1151)}},{type:'abs',data:{axis:'y',value:Math.round(y*32767/719)}}]});
const btn=down=>send('input-send-event',{events:[{type:'btn',data:{button:'left',down}}]});
async function click(x,y){await move(x,y);await sleep(80);await btn(true);await sleep(80);await btn(false);await sleep(250);}
async function key(qcode){await send('send-key',{keys:[{type:'qcode',data:qcode}],'hold-time':35});await sleep(70);}
async function typeChar(c){
 if(c===' '){await key('spc');return;}
 if(c==='.'){await key('dot');return;}
 if(c==='/'){await key('slash');return;}
 if(c==='-'){await key('minus');return;}
 if(c==='='){await key('equal');return;}
 if(c>='A' && c<='Z'){await key('shift');await key(c.toLowerCase());return;}
 await key(c);
}
async function typeStr(s){for(const c of s)await typeChar(c);await key('ret');}
async function shot(name){
 const file='build/'+name+'.ppm';
 await send('screendump',{filename:file});
 if(fs.existsSync('build/../tools/preview.js')){}
}
(async()=>{
 await send('qmp_capabilities');
 const deadline=Date.now()+240000;
 while(Date.now()<deadline){
  const log=fs.existsSync(logPath)?fs.readFileSync(logPath,'utf8'):'';
  if(log.includes('Desktop frame') || log.includes('STATKY STOP'))break;
  await sleep(300);
 }
 const log0=fs.readFileSync(logPath,'utf8');
 console.log('boot:',log0.includes('Desktop frame')?'desktop':'FAIL', 'bytes',log0.length);
 if(!log0.includes('Desktop frame')){console.log(log0.slice(-1200));try{await send('quit');}catch{}setTimeout(()=>process.exit(1),500);return;}
 await sleep(2500);
 await click(650,692);await sleep(900);
 await click(751,501);await sleep(900);
 const cmd='linux /Linux/opt/QQ/qq --disable-crashpad-for-testing --no-sandbox --no-zygote --single-process --ozone-platform=x11 --disable-gpu';
 console.log('typing:',cmd);
 await typeStr(cmd);
 const start=Date.now(),end=start+waitSec*1000;
 while(Date.now()<end){
  await sleep(1000);
  const log=fs.readFileSync(logPath,'utf8');
  if(/Fault |User exception|STATKY STOP|ELF exit|Application stopped/.test(log))break;
  if(Date.now()-start>15000 && (Date.now()-start)%15000<1200){
   await shot('qq-progress');
   console.log('log bytes',log.length,'tail:',log.slice(-200).replace(/\r/g,''));
  }
 }
 await shot('qq-final');
 try{require('child_process').execFileSync(process.execPath,['tools/preview.js','qq-final']);}catch{}
 try{await send('quit');}catch{}
 setTimeout(()=>process.exit(0),1000);
})();
