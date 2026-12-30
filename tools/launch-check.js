const {spawn}=require('child_process'),fs=require('fs'),readline=require('readline'),assert=require('assert');
const sleep=n=>new Promise(r=>setTimeout(r,n));
const gpu=process.argv.includes('--gpu');
let vm,id=0;
const pending=new Map();
function send(execute,args={}){
 return new Promise((resolve,reject)=>{
  let n=++id; pending.set(n,msg=>msg.error?reject(Error(JSON.stringify(msg.error))):resolve(msg.return));
  vm.stdin.write(JSON.stringify({execute,arguments:args,id:n})+'\n');
 });
}
const third=process.argv.includes('--third');
const sata=process.argv.includes('--sata');
const storage=sata||process.argv.includes('--disks');
if(storage||third)require('child_process').execFileSync(process.execPath,
 ['tools/mkfs.js','build/launch-home.img','15','--mbr=2048']);
const extra=sata?['-device','ich9-ahci,id=ahci']:[];
if(third)extra.push('-drive','file=build/launch-scratch.img,format=raw,if=ide,index=2,snapshot=on');
if(storage)for(const i of [0,1]){
 const file='build/Statky-Storage/Data'+(4+2*i)+'.vmdk';
 assert(fs.existsSync(file),'Export Statky-Storage with -Samples -StorageDemo first');
 extra.push('-drive','file='+file+',format=vmdk,snapshot=on,'+(sata?'if=none,id=d'+i:'if=ide,index='+(2+i)));
 if(sata)extra.push('-device','ide-hd,drive=d'+i+',bus=ahci.'+i);
}
const persist=process.argv.includes('--persist');
async function boot(image='build/Statky.img'){
 fs.writeFileSync('build/launch.log','');
 vm=spawn('qemu/qemu-system-x86_64.exe',['-L','qemu/share','-machine','pc,vmport=on','-cpu','qemu64','-m','512','-vga','vmware','-net','none',...(gpu?['-device','virtio-gpu-gl-pci','-display','egl-headless']:['-display','none']),'-qmp','stdio','-serial','file:build/launch.log','-drive','file='+image+',format=raw,if=ide'+(persist?'':',snapshot=on'),'-drive',(storage||third)?'file=build/launch-home.img,format=raw,if=ide,index=1,snapshot=on':'file=build/launch-scratch.img,format=raw,if=ide,index=1',...extra],{windowsHide:true});
 vm.stderr.pipe(process.stderr);
 vm.on('close',code=>{
  if(pending.size){console.error('QEMU exited during QMP request',code);process.exitCode=1;}
 });
 readline.createInterface({input:vm.stdout}).on('line',line=>{
  const m=JSON.parse(line);
  if(pending.has(m.id)){pending.get(m.id)(m);pending.delete(m.id);}
 });
 await send('qmp_capabilities');
 const deadline=Date.now()+20000;
 while(Date.now()<deadline && !fs.readFileSync('build/launch.log','utf8').includes('Desktop frame'))await sleep(200);
 await sleep(800);
 assert((await send('query-mice')).some(m=>m.current && m.absolute));
}
const move=(x,y)=>send('input-send-event',{events:[{type:'abs',data:{axis:'x',value:Math.round(x*32767/1151)}},{type:'abs',data:{axis:'y',value:Math.round(y*32767/719)}}]});
const btn=down=>send('input-send-event',{events:[{type:'btn',data:{button:'left',down}}]});
async function click(x,y){await move(x,y);await sleep(60);await btn(true);await sleep(60);await btn(false);await sleep(220);}
async function type(keys){for(const data of keys){await send('send-key',{keys:[{type:'qcode',data}],'hold-time':30});await sleep(persist?125:85)}}
async function shot(name){await send('screendump',{filename:'build/'+name+'.ppm'});}
async function quit(){const p=new Promise(r=>vm.once('close',r));await send('quit');await p;}
// Sample the plotted lines above their idle baselines at the default 1152x720.
async function gpuCheck(snap){
 await click(475,690);await sleep(500);await click(244,190);
 await click(254,544);await snap('GPUidle');
 await click(475,690);await sleep(450);
 await click(420,483);await sleep(650);await click(930,360);await sleep(800);
 await click(315,556);await sleep(800);await click(450,690);
 for(let i=0;i<65;i++){
  await sleep(1500);await shot('GPUload');
  const img=fs.readFileSync('build/GPUload.ppm');
  const pixel=img.length-1152*720*3;
  function trace(x,y,w,h){
   for(let j=y;j<y+h;j++)for(let k=x;k<x+w;k++)
    if(img.readUIntBE(pixel+(j*1152+k)*3,3)===0x8251af)return true;
   return false;
  }
  if(trace(600,259,74,84)&&trace(891,259,74,84)&&trace(891,378,74,57)){
   require('child_process').execFileSync(process.execPath,['tools/preview.js','GPUload']);
   await quit();
   const log=fs.readFileSync('build/launch.log','utf8');
   assert(log.includes('PASS VirGL triangle readback') && !log.includes('User exception'),log);
   console.log('PASS VirGL, 3D and Copy activity, display memory');
   return;
  }
 }
 throw Error('No GPU load detected');
}
async function dragCheck(snap){
 // Compare identical focus transitions, after the first wallpaper load.
 await click(475,690);await sleep(620);await click(475,690);
 await move(80,50);await snap('BeforeDrag');
 await click(475,690);await sleep(550);await click(244,190);await click(254,544);
 await move(395,100);await sleep(120);await btn(true);await sleep(250);
 const start=Date.now();
 while(Date.now()-start<4500){
  const f=(Date.now()-start)*0.004;
  await move(395+Math.round(140*Math.sin(f)),100+Math.round(64*Math.sin(f*1.5)));
  await sleep(14);
 }
 await move(505,160);await sleep(180);await btn(false);await snap('Dragged');
 await click(475,690);await move(80,50);await snap('Minimized');
 await click(475,690);await move(80,50);await snap('RestoredDrag');
 await quit();
 const pixels=name=>fs.readFileSync('build/'+name+'.ppm').subarray(-1152*720*3);
 const before=pixels('BeforeDrag'),after=pixels('Minimized');
 // Ignore the taskbar clock and running-app indicators.
 assert(before.subarray(0,1152*650*3).equals(after.subarray(0,1152*650*3)),'drag residue');
 for(const name of ['Dragged','RestoredDrag']){
  const img=pixels(name);
  // The translated graph must have Copy samples above its idle line.
  let copy=false;
  for(let y=320;y<402;y++)for(let x=1010;x<1074;x++)
   if(img.readUIntBE((y*1152+x)*3,3)===0x8251af)copy=true;
  assert(copy,name+' missing Copy history');
 }
 assert(!fs.readFileSync('build/launch.log','utf8').includes('User exception'));
 console.log('PASS drag, Copy history, clean minimize and restore');
}
async function persistenceCheck(){
 const disk='build/launch-system.img';
 fs.copyFileSync('build/Statky.img',disk);
 const exec=require('child_process').execFileSync;
 exec(process.execPath,['tools/mkfs.js','build/launch-scratch.img','15','--mbr=2048',
   'build/system/ClickLab.stx=/ClickLab.stx','build/probe.elf=/probe.elf','build/linux-tools.elf=/statbox.elf']);
 const command=async str=>{await type([...str].map(c=>c==='.'?'dot':c===' '?'spc':c==='/'?'slash':c).concat('ret'));await sleep(500)};
 const log=()=>fs.readFileSync('build/launch.log','utf8');
 await boot(disk);await click(650,692);await sleep(600);
 await command('mkdir saved');
 await command('cd /home');await command('mkdir saved');
 for(const dir of ['one','two','three','four']){
  await command('mkdir '+dir);await command('rm '+dir);
 }
 await command('ls');await sleep(1000);await shot('ExfatSaved');
 assert(!/timeout|write failed/.test(log()),log());
 await quit();
 for(const file of [disk,'build/launch-scratch.img']){
  const report=exec('python',['tools/exfat_validate.py',file],{encoding:'utf8'});
  assert(report.includes("dir 'saved'"),'mkdir did not persist on '+file);
 }
 await boot(disk);
 assert(log().includes('Disk1 mounted') && log().includes('Pulse.stx') && log().includes('Atlas.stx') && !log().includes('Bad module image'),log());
 await click(475,690);await sleep(800);await shot('RebootPulse');
 await click(650,692);await sleep(650);
 await command('linux /home/probe.elf');await command('linux /home/statbox.elf seq 3');
 await shot('RebootLinux');await command('run /home/clicklab.stx');
 await sleep(600);await click(480,435);await sleep(450);await shot('RebootLab');
 await quit();
 assert.equal((log().match(/ELF exit 0/g)||[]).length,2,log());
 assert(log().includes('/ClickLab.stx') && !/Fault |User exception|Bad module/.test(log()),log());
 console.log('PASS persistent exFAT, two writable disks, reboot, Pulse and three samples');
}
async function test(){
 if(persist)return persistenceCheck();

 const scratchFiles=['build/system/Bench.stx=/Other/Test.stx','build/system/Hello.stx=/Demo.stx','abi.h=/Bad.stx','build/probe.elf=/probe','build/win-hello.exe=/hello.exe'];
 const haveCrt=fs.existsSync('build/win-crt.exe');
 if(haveCrt)scratchFiles.push('build/win-crt.exe=/crt.exe');
 require('child_process').execFileSync(process.execPath,['tools/mkfs.js','build/launch-scratch.img','8','--mbr=2048',...scratchFiles]);
 await boot();
 const snap=async name=>{await sleep(620);await shot(name);require('child_process').execFileSync(process.execPath,['tools/preview.js',name]);};
 if(process.argv.includes('--win')){
  const command=async str=>type([...str].map(c=>c==='.'?'dot':c===' '?'spc':c==='/'?'slash':c==='-'?'minus':c).concat('ret'));
  await click(650,692);await sleep(650);
  await command('cd /home');await command('run hello.exe');await sleep(900);
  if(haveCrt){await command('run crt.exe');await sleep(900);}
  await snap('WinHello');await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert(log.includes('/hello.exe') && (log.match(/Win32 exit 0/g)||[]).length===(haveCrt?2:1) && !/Fault |User exception/.test(log),log);
  assert(!haveCrt || log.includes('/crt.exe'),log);
  console.log('PASS Win32 PE32 loader, WinAPI thunks and console output'+(haveCrt?' (incl. MinGW UCRT printf)':''))
 }
 if(process.argv.includes('--motion')){
  const dbl=async(x,y)=>{await move(x,y);await sleep(60);for(let i=0;i<2;i++){await btn(true);await sleep(40);await btn(false);if(!i)await sleep(80);}};
  const rclick=async(x,y)=>{await move(x,y);await sleep(60);await send('input-send-event',{events:[{type:'btn',data:{button:'right',down:true}}]});await sleep(60);await send('input-send-event',{events:[{type:'btn',data:{button:'right',down:false}}]});};
  await dbl(520,100);await sleep(700);await snap('Maximized');
  await dbl(520,25);await sleep(700);await snap('RestoredFromMax');
  const keyev=async(k,down)=>send('input-send-event',{events:[{type:'key',data:{down,key:{type:'qcode',data:k}}}]});
  await keyev('alt',true);await sleep(40);await keyev('tab',true);await sleep(40);await keyev('tab',false);await keyev('alt',false);
  await sleep(90);await shot('AltTab');await sleep(500);
  await rclick(1000,705);await sleep(350);await snap('TaskMenu');
  await click(1040,650);await sleep(450);await snap('ControlCenter');
  await click(844,134);await sleep(180);await snap('Toast');
  await sleep(1300);await snap('ToastGone');
  await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert(/Desktop frame/.test(log) && !/Fault |User exception/.test(log),log);
  console.log('PASS motion snapshots (maximize/restore, Alt+Tab overlay, animated menus, toast)');return;
 }
 if(process.argv.includes('--drag'))return dragCheck(snap);
 if(gpu)return gpuCheck(snap);
 const command=async str=>type([...str].map(c=>c==='.'?'dot':c===' '?'spc':c==='/'?'slash':c==='-'?'minus':c).concat('ret'));
 if(process.argv.includes('--orbit')){
  await click(650,692);await sleep(650);await command('linux orbit.elf');
  await sleep(1600);await move(70,50);await snap('Orbit');
  const read=name=>fs.readFileSync('build/'+name+'.ppm').subarray(-1152*720*3);
  const initial=read('Orbit');
  const offset=initial.indexOf(Buffer.from([247,249,254,247,249,254,247,249,254]));
  let origin=-1;
  for(let i=Math.max(0,offset-offset%3);i<initial.length-1152*400*3;i+=3){
   if(initial.readUIntBE(i,3)===0xf7f9fe && i>=552*3 && initial.readUIntBE(i+230*3,3)===0xf7f9fe &&
      initial.readUIntBE(i+1152*400*3,3)===0xf7f9fe && initial.readUIntBE(i-3,3)!==0xf7f9fe){origin=i/3;break;}
  }
  assert(origin>=0,'Orbit panel missing');
  const x=origin%1152-552,y=Math.floor(origin/1152);
  console.log('Orbit client',x,y);
  await click(x+310,y+220);await sleep(800);await snap('OrbitZoom');
  await click(x+670,y+255);await snap('OrbitColor');
  await click(x+731,y+165);await sleep(800);await snap('OrbitJulia');
  function changed(a,b){
   let n=0;
   for(let j=y;j<y+464;j+=4)for(let i=x;i<x+552;i+=4){
    const off=(j*1152+i)*3;
    if(a.readUIntBE(off,3)!==b.readUIntBE(off,3))n++;
   }
   return n;
  }
  const zoom=read('OrbitZoom'),color=read('OrbitColor'),julia=read('OrbitJulia');
  assert(changed(initial,zoom)>500 && changed(zoom,color)>500 && changed(color,julia)>500,'canvas failed to respond');
  await click(x+777,y-23);await sleep(600);
  await click(340,138);await sleep(350);await command('linux orbit.elf');
  await sleep(1600);await move(70,50);await snap('OrbitReopened');
  assert(changed(initial,read('OrbitReopened'))<25,'initial canvas did not return');
  await click(x+777,y-23);await sleep(450);
  await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert(log.split('/Linux/bin/orbit.elf').length===3 && log.split('Application stopped').length>=3 && !/Fault |User exception|STATKY STOP/.test(log),log);
  console.log('PASS Linux framebuffer');return;
 }
 if(third){
  await click(416,357);await snap('ThirdDisk');
  await click(650,692);await sleep(620);await command('cd /disk2');await command('ls');
  await snap('ThirdList');await command('run demo.stx');await sleep(800);await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert(log.includes('Disk2 mounted') && log.includes('/Demo.stx') && !log.includes('User exception'),log);
  console.log('PASS third disk mount and launch');return;
 }
 if(storage){
  await snap(sata?'Sata':'Disks');
  await click(650,692);await sleep(600);await command('disks');await snap(sata?'SataList':'DiskList');
  await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert(log.includes('Desktop frame') && !/Fault |User exception|STATKY STOP/.test(log),log);
  assert.strictEqual((log.match(/disk detected/g)||[]).length,2,log);
  assert.strictEqual((log.match(/BIOS disk detected/g)||[]).length,sata?2:0,log);
  console.log('PASS storage inventory');return;
 }
 if(process.argv.includes('--linux')){
  await click(650,692);await sleep(650);
  const commands=['linux uname -a','linux ls /','linux cat /welcome.txt','linux wc /welcome.txt','linux seq 3','linux id'];
  if(process.argv.includes('--all'))commands.push(...['arch','basename /welcome.txt','dirname /bin/a','echo statky','grep inux /welcome.txt','head /welcome.txt','hostname','nl /welcome.txt','pwd','rev /welcome.txt','stat /welcome.txt','true','uptime','false'].map(c=>'linux '+c));
  commands.push('linux /home/probe ok','linux /linux/bin/dynmain.elf','linux large.elf','linux large.elf');
  commands.push('linux complex.elf');
  for(const cmd of commands){await command(cmd);await sleep(450);}
  await snap('Linux');await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert.equal((log.match(/large[.]elf/g)||[]).length,2,log);
  assert(log.includes('/probe') && log.includes('/Linux/bin/dynmain.elf') && log.includes('/System/Apps/Prism.stx'),log);
  assert.equal((log.match(/ELF exit 0/g)||[]).length,commands.length-(commands.includes("linux false")?1:0),log);
  if(commands.includes("linux false"))assert.equal((log.match(/ELF exit nonzero/g)||[]).length,1,log);
  assert(!/Fault |User exception|STATKY STOP/.test(log),log);
  console.log('PASS Linux ELF, argv, terminal, directory and file IO');return;
 }
 await click(420,483);await snap('AppsList');
 await click(930,360);await snap('BenchOpen');
 await click(940,116);await sleep(500);
 await click(650,692);await sleep(550);
 await command('cd /home');
 await command('run other/test.stx');await snap('TermTest');
 await type(['esc']);await sleep(550);
 await command('run demo.stx');await snap('OtherDemo');
 await type(['esc']);await sleep(450);
 await command('run demo.stx');await snap('ThirdInstance');
 await type(['esc']);await sleep(400);
 await click(750,690);await snap('Restored');
 await click(940,116);await sleep(550);
 await command('run bad.stx');await snap('BadImage');
 await type(['ret']);await sleep(400);
 await command('run demo.stx');await snap('Reused');
 await click(400,690);await snap('Processes');
 await quit();
 const log=fs.readFileSync('build/launch.log','utf8').replace(/\r/g,'');
 const start=log.indexOf('Desktop frame');
 assert(start>=0 && !log.slice(0,start).includes('/Bench.stx'), log);
 const events=log.slice(start).split('\n').filter(x=>x.endsWith('.stx') || x==='Application stopped' || x==='Bad module image');
 // Current dock layout keeps the WebDeck tile at the last fixed slot, so the
 // restore click opens it; the failed load also logs the bad .stx path.
 assert.deepStrictEqual(events,['/System/Apps/Bench.stx','Application stopped','/Other/Test.stx','/Demo.stx','/Demo.stx','Bad module image','/Bad.stx','/Demo.stx']);
 assert(!log.includes('User exception'),log);
 console.log('PASS standalone app launch, second volume, close, failed load and slot reuse');
}
test().catch(e=>{console.error(e);vm?.kill();process.exitCode=1});
