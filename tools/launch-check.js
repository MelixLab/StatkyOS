const {spawn}=require('child_process'),fs=require('fs'),readline=require('readline'),assert=require('assert');
const sleep=n=>new Promise(r=>setTimeout(r,n));
let vm,id=0;
const pending=new Map();
function send(execute,args={}){
 return new Promise((resolve,reject)=>{
  let n=++id; pending.set(n,msg=>msg.error?reject(Error(JSON.stringify(msg.error))):resolve(msg.return));
  vm.stdin.write(JSON.stringify({execute,arguments:args,id:n})+'\n');
 });
}
async function boot(image='build/Statky.img'){
 vm=spawn('qemu/qemu-system-x86_64.exe',['-L','qemu/share','-machine','pc,vmport=on','-cpu','qemu64','-m','512','-vga','vmware','-net','none','-display','none','-qmp','stdio','-serial','file:build/launch.log','-drive','file='+image+',format=raw,if=ide,snapshot=on','-drive','file=build/launch-scratch.img,format=raw,if=ide,index=1'],{windowsHide:true});
 vm.stderr.pipe(process.stderr);
 readline.createInterface({input:vm.stdout}).on('line',line=>{
  const m=JSON.parse(line);
  if(pending.has(m.id)){pending.get(m.id)(m);pending.delete(m.id);}
 });
 await send('qmp_capabilities');await sleep(3200);
 assert((await send('query-mice')).some(m=>m.current && m.absolute));
}
const move=(x,y)=>send('input-send-event',{events:[{type:'abs',data:{axis:'x',value:Math.round(x*32767/1151)}},{type:'abs',data:{axis:'y',value:Math.round(y*32767/719)}}]});
const btn=down=>send('input-send-event',{events:[{type:'btn',data:{button:'left',down}}]});
async function click(x,y){await move(x,y);await sleep(60);await btn(true);await sleep(60);await btn(false);await sleep(220);}
async function type(keys){for(const data of keys){await send('send-key',{keys:[{type:'qcode',data}],'hold-time':30});await sleep(85)}}
async function shot(name){await send('screendump',{filename:'build/'+name+'.ppm'});}
async function quit(){const p=new Promise(r=>vm.once('close',r));await send('quit');await p;}
async function test(){

 require('child_process').execFileSync(process.execPath,['tools/mkfs.js','build/launch-scratch.img','8','--mbr=2048',
   'build/system/Bench.exe=/Other/Test.exe','build/system/Hello.exe=/Demo.exe','abi.h=/Bad.exe']);
 await boot();
 const snap=async name=>{await sleep(620);await shot(name);require('child_process').execFileSync(process.execPath,['tools/preview.js',name]);};
 const command=async str=>type([...str].map(c=>c==='.'?'dot':c===' '?'spc':c==='/'?'slash':c).concat('ret'));
 await click(420,483);await snap('AppsList');
 await click(930,360);await snap('BenchOpen');
 await click(920,96);await sleep(500);
 await click(676,692);await sleep(550);
 await type(['d']);await send('send-key',{keys:['shift','semicolon'].map(data=>({type:'qcode',data})),'hold-time':40});await sleep(130);await type(['ret']);
 await command('run other/test.exe');await snap('TermTest');
 await type(['esc']);await sleep(550);
 await command('run demo.exe');await snap('OtherDemo');
 await type(['esc']);await sleep(450);
 await command('run demo.exe');await snap('ThirdInstance');
 await type(['esc']);await sleep(400);
 await click(750,690);await snap('Restored');
 await click(920,96);await sleep(550);
 await command('run bad.exe');await snap('BadImage');
 await type(['ret']);await sleep(400);
 await command('run demo.exe');await snap('Reused');
 await click(400,690);await snap('Processes');
 await quit();
 const log=fs.readFileSync('build/launch.log','utf8').replace(/\r/g,'');
 const start=log.indexOf('Desktop frame');
 assert(start>=0 && !log.slice(0,start).includes('/Bench.exe'), log);
 const events=log.slice(start).split('\n').filter(x=>x.endsWith('.exe') || x==='Application stopped' || x==='Bad module image');
 assert.deepStrictEqual(events,['/System/Apps/Bench.exe','Application stopped','/Other/Test.exe','/Demo.exe','/Demo.exe','Application stopped','Bad module image','/Demo.exe']);
 assert(!log.includes('User exception'),log);
 console.log('PASS standalone app launch, second volume, close, failed load and slot reuse');
}
test().catch(e=>{console.error(e);vm?.kill();process.exitCode=1});
