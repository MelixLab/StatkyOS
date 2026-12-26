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
 vm=spawn('qemu/qemu-system-x86_64.exe',['-L','qemu/share','-machine','pc,vmport=on','-cpu','qemu64','-m','256','-vga','vmware','-net','none','-display','none','-qmp','stdio','-serial','file:build/interaction.log','-drive','file='+image+',format=raw,if=ide,snapshot=on','-drive','file=build/interaction.img,format=raw,if=ide,index=1'],{windowsHide:true});
 vm.stderr.pipe(process.stderr);
 readline.createInterface({input:vm.stdout}).on('line',line=>{
  const m=JSON.parse(line);
  if(pending.has(m.id)){pending.get(m.id)(m);pending.delete(m.id);}
 });
 await send('qmp_capabilities');await sleep(1500);
 assert((await send('query-mice')).some(m=>m.current && m.absolute));
}
const move=(x,y)=>send('input-send-event',{events:[{type:'abs',data:{axis:'x',value:Math.round(x*32767/1151)}},{type:'abs',data:{axis:'y',value:Math.round(y*32767/719)}}]});
const btn=down=>send('input-send-event',{events:[{type:'btn',data:{button:'left',down}}]});
async function click(x,y){await move(x,y);await sleep(60);await btn(true);await sleep(60);await btn(false);await sleep(220);}
async function type(keys){for(const data of keys){await send('send-key',{keys:[{type:'qcode',data}],'hold-time':30});await sleep(85)}}
async function shot(name){await send('screendump',{filename:'build/'+name+'.ppm'});}
async function quit(){const p=new Promise(r=>vm.once('close',r));await send('quit');await p;}
async function test(){
 const vol=Buffer.alloc(1024*1024);vol.write('STATKY-ATLAS-01');fs.writeFileSync('build/interaction.img',vol);
 await boot();
 await click(230,344);await click(313,195);await type(['w','o','r','k','ret']);
 await click(923,283);await click(205,194);await type(['d','e','m','o','ret','h','e','l','l','o']);await shot('editing');
 await click(912,159);await shot('saved');await quit();
 const disk=fs.readFileSync('build/interaction.img');
 assert.equal(disk.toString('ascii',512,516),'work');assert.equal(disk.readUInt16LE(1014),1);
 assert.equal(disk.toString('ascii',1024,1028),'demo');assert.equal(disk.toString('ascii',1048,1053),'hello');assert.equal(disk.readUInt16LE(1524),1);
 await boot();await click(230,344);await click(923,283);await shot('persisted');
 await click(923,283);await shot('reopened');await click(193,157);await click(236,436);await shot('apps');
 await move(535,669);await sleep(130);await btn(true);await sleep(70);await btn(false);await sleep(35);await shot('transition');await sleep(550);await click(312,152);await click(350,428);await shot('processes');
 await click(780,509);await click(780,509);await click(902,509);await click(760,431);await click(902,509);await sleep(650);
 await shot('restart');await move(505,99);await sleep(80);await btn(true);await sleep(80);await move(419,142);await sleep(200);await btn(false);await sleep(300);await shot('dragged');
 for(const [x,y] of [[0,0],[1151,0],[1151,719],[0,719]]){await move(x,y);await sleep(120);await shot('corner'+x+'_'+y);}
 await send('inject-nmi');await sleep(400);await shot('stop');await type(['r']);await sleep(1800);await shot('reboot');await quit();
  const log=fs.readFileSync('build/interaction.log','utf8');console.log(log);
 for(const check of ['Notes paused','Notes resumed','Notes stopped','Notes restarted','STATKY STOP','NON-MASKABLE INTERRUPT'])assert(log.includes(check));
 assert(log.lastIndexOf('Desktop frame')>log.indexOf('STATKY STOP'));
 await boot();
 const monitor=async()=>{await click(535,669);await sleep(450);await click(312,152)};
 const stop=async row=>{await click(350,240+47*row);await click(902,509);await click(760,431)};
 await monitor();
 await click(350,381);await click(780,509);await click(780,509);
 await stop(3);await click(902,509);
 await stop(2);await monitor();
 await click(350,287);await click(902,509);await shot('warning');await click(612,432);
 await stop(0);await sleep(1400);await shot('restored');
 await monitor();await stop(1);await sleep(8500);await shot('unsupervised');
 const live=fs.readFileSync('build/interaction.log','utf8');
 assert(!live.includes('STATKY STOP'));
 await click(902,509);await stop(1);await click(350,240);await click(902,509);await shot('critical');
 await click(760,431);await sleep(5000);await shot('unavailable');await quit();
 const result=fs.readFileSync('build/interaction.log','utf8');console.log(result);
 for(const msg of ['Atlas paused','Atlas resumed','Atlas stopped','Pulse stopped','Beacon restarting service','Beacon stopped','DESKTOP SERVICE UNAVAILABLE','0x44534B01'])assert(result.includes(msg),msg);
 for(const name of ['Atlas.stx','Pulse.stx','Beacon.stx','Prism.stx','Beacon stopped','Prism stopped'])assert.equal(result.split(name).length,3,name);
 if(process.argv.includes('--hang')){
  await boot('build/hang-test.img');await sleep(4200);await click(535,669);await sleep(500);await click(312,152);await shot('recovery');await quit();
  const trace=fs.readFileSync('build/interaction.log','utf8');console.log(trace);
  assert(trace.includes('Beacon restarting service') && trace.split('Pulse.stx').length===3 && !trace.includes('STATKY STOP'));
 }
}
const timer=setTimeout(()=>{vm?.kill();process.exit(1)},160000);
test().catch(e=>{console.error(e);vm?.kill();process.exitCode=1}).finally(()=>clearTimeout(timer));


