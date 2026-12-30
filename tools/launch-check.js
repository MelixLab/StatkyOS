const {spawn}=require('child_process'),fs=require('fs'),readline=require('readline'),assert=require('assert');
const sleep=n=>new Promise(r=>setTimeout(r,n));
const resumeDeps=process.argv.includes('--store-deps-run');
const storeDeps=resumeDeps || process.argv.includes('--store-deps-check');
const storeBase=storeDeps || process.argv.includes('--store-base-check');
const storeCheck=storeBase || process.argv.includes('--store-check');
const gpu=process.argv.includes('--gpu');
const showChrome=process.argv.includes('--chrome-preview');
const networkCheck=process.argv.includes('--chrome-network-check');
const networked=showChrome || networkCheck;
const previewLog='build/preview-'+process.pid+'.log';
const offlineGUI=networked || process.argv.includes('--chrome-offline');
const gui=offlineGUI || process.argv.includes('--chrome-gui');
const headless=process.argv.includes('--chrome-headless');
const forkGui=process.argv.includes('--fork-gui');
const x11=forkGui || process.argv.includes('--x11');
const chromeDir=process.env.STATKY_CHROME_DIR || (fs.existsSync('D:/Statky-build-archive/Chrome.img')?'D:/Statky-build-archive':'build/ChromeStable');
const chromeDisk=chromeDir+'/Chrome.img';
const savedChrome=!x11 && !process.argv.includes('--linux') && !process.argv.includes('--orbit') && (gui || headless || process.argv.includes('--glibc') || process.argv.includes('--chrome-version') || process.argv.includes('--chrome-runtime')) && fs.existsSync(chromeDisk);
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
// Preview exposes the guest NIC to Statky. The Linux ABI currently only
// provides AF_UNIX. Revisit sandboxing before enabling Internet sockets.
if(offlineGUI){
 assert(process.argv.length===3 && savedChrome,'Use a single Chrome test option with a snapshot Chrome disk');
 if(networked){
  console.warn('Statky network: RTL8139 + QEMU NAT. Linux Chrome: local sockets only, sandbox disabled. Snapshot disks.');
  console.log('Booting Statky. Serial log: '+previewLog);
 }else console.warn('Offline GUI diagnostic only. Chrome sandbox disabled, QEMU network off, both disks snapshot-only.');
}
const chromeRuntime=(storeCheck && !storeBase) || gui || x11 || headless || process.argv.includes('--chrome-runtime') || process.argv.includes('--chrome-version');
async function boot(image=chromeRuntime?'build/Statky-Chrome.img':'build/Statky.img'){
 if(showChrome)await attachStore(['tools/store-bridge.py','--serve']);
 const serial=storeCheck?'build/store-check.log':networked?previewLog:'build/launch.log';
 const net=networked?['-netdev','user,id=n0','-device','rtl8139,netdev=n0']:['-net','none'];
 fs.writeFileSync(serial,'');
 vm=spawn('qemu/qemu-system-x86_64.exe',['-L','qemu/share','-machine','pc,vmport=on',...(networked?['-accel','tcg,tb-size=256']:[]),'-cpu',(storeCheck||chromeRuntime||process.argv.includes('--glibc'))?'qemu64,+rdrand':'qemu64','-m','512','-vga','vmware',...net,...(showChrome?[]:gpu?['-device','virtio-gpu-gl-pci','-display','egl-headless']:['-display','none']),'-qmp','stdio','-serial','file:'+serial,'-drive','file='+image+',format=raw,if=ide'+(persist?'':',snapshot=on'),'-drive',storeCheck?'file=build/store-check-home.img,format=raw,if=ide,index=1':(storage||third)?'file=build/launch-home.img,format=raw,if=ide,index=1,snapshot=on':savedChrome?'file='+chromeDisk+',format=raw,if=ide,index=1,snapshot=on':'file=build/launch-scratch.img,format=raw,if=ide,index=1',...extra],{windowsHide:!showChrome});
 vm.stderr.pipe(process.stderr);
 vm.on('close',code=>{
  if(pending.size){console.error('QEMU exited during QMP request',code);process.exitCode=1;}
 });
 readline.createInterface({input:vm.stdout}).on('line',line=>{
  const m=JSON.parse(line);
  if(pending.has(m.id)){pending.get(m.id)(m);pending.delete(m.id);}
 });
 await send('qmp_capabilities');
 const deadline=Date.now()+(chromeRuntime || storeCheck?90000:20000);
 while(Date.now()<deadline && !fs.readFileSync(serial,'utf8').includes('Desktop frame'))await sleep(200);
 assert(fs.readFileSync(serial,'utf8').includes('Desktop frame'),'Desktop boot timeout');
 await sleep(offlineGUI || storeCheck?2200:800);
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
 assert.equal((log().match(/ELF exit 0\b/g)||[]).length,2,log());
 assert(log().includes('/ClickLab.stx') && !/Fault |User exception|Bad module/.test(log()),log());
 console.log('PASS persistent exFAT, two writable disks, reboot, Pulse and three samples');
}
async function attachStore(args){
 const bridge=spawn('python',args,{windowsHide:true});
 bridge.stderr.pipe(process.stderr);
 const bridgeDone=new Promise(resolve=>bridge.once('exit',resolve));
 const port=await new Promise((resolve,reject)=>{
   bridge.once('error',reject);
   bridge.stdout.once('data',data=>resolve(Number(data.toString().trim())));
   bridge.once('exit',()=>reject(Error('store bridge failed')));
 });
 extra.push('-serial','tcp:127.0.0.1:'+port);
 return {bridgeDone};
}
async function storeTest(){
 assert(process.argv.length===3);
 const exec=require('child_process').execFileSync;
 if(!resumeDeps)exec(process.execPath,['tools/mkfs.js','build/store-check-home.img','16','--mbr=2048']);

 const snap=async name=>{await move(50,50);await sleep(600);await shot(name);exec(process.execPath,['tools/preview.js',name]);};
 // Only the isolated fixture uses this green logo. Check guest-rendered pixels.
 const checkLogo=(name,x,y,w,h)=>{
   const rgb=fs.readFileSync('build/'+name+'.ppm').subarray(-1152*720*3);
   let green=0;
   for(let j=y;j<y+h;j++)for(let i=x;i<x+w;i++){
     const p=(j*1152+i)*3;
     if(rgb[p+1]>35+Math.max(rgb[p],rgb[p+2]))green++;
   }
   assert(green>20,name+' missing package icon');
 };
 const log=()=>fs.readFileSync('build/store-check.log','utf8');
 const untilLog=async pattern=>{
   for(let i=0;i<120;i++){
     if(pattern.test(log()))return;
     await sleep(250);
   }
   throw Error('Timeout waiting for '+pattern+'\n'+log());
 };
 const open=async()=>{
  await boot();await click(650,692);await sleep(1100);
  await type(['s','t','o','r','e','ret']);await sleep(1800);
 };
 const runDeps=async()=>{
   await open();await click(302,318);await sleep(1800);await snap('StoreDependencies');
   await click(925,291);await untilLog(/Store private libraries ready/);
   await untilLog(/X11 PutImage bottom row/);await snap('StoreWithLibraries');
   if(!resumeDeps){
     assert(log().includes('Linux application metadata loaded'));
     checkLogo('StoreDependencies',420,260,58,55);
     checkLogo('StoreWithLibraries',248,145,32,32);
     checkLogo('StoreWithLibraries',828,670,44,44);
   }
   await quit();
   console.log('PASS XPaint with 5 private dependencies on base image after offline reboot');
 };
 if(resumeDeps)return runDeps();
 const {bridgeDone}=await attachStore(['tools/store-fixture.py',...(storeDeps?['--deps']:storeBase?['--art']:[])]);
 await boot();await click(375,692);await sleep(1600);await snap('StoreMenu');
 await click(720,201);await untilLog(/Store[.]stx/);await sleep(storeBase && !storeDeps?7000:2400);await snap('StoreFront');
 // Online is the default and no source disk is attached.
 if(storeDeps){
   await type(['x','p','a','i','n','t','ret']);await sleep(1800);await snap('StoreDependency');
   await click(925,291);
   for(let j=0;j<420 && !log().includes('Store installed');j++)await sleep(500);
   await snap('StoreBundle');await untilLog(/Store installed[\s\S]*xpaint.elf/);
   await quit();assert.equal(await bridgeDone,0);extra.splice(-2);
   await runDeps();
   return;
 }
 await click(562,239);await sleep(600);await snap('StoreOffice');
 await click(949,595);await sleep(600);await snap('StoreOfficeMore');
 await click(430,238);await sleep(600);
 await type(['w','e','i','x','i','n','ret']);await sleep(800);await snap('StoreSearch');
 await click(495,312);await sleep(650);await snap('StoreVendor');
 await click(302,271);await sleep(650);
 await type(['h','e','l','l','o','ret']);await sleep(900);await click(563,593);
 await sleep(storeBase?6000:1700);await snap('StoreOnline');
 await click(819,291);await untilLog(/Store saved/);await snap('StoreDownload');
 await quit();assert.equal(await bridgeDone,0);
 exec('python',['-c', "import runpy,pathlib; f=runpy.run_path('tools/store-fixture.py');assert f['deb'] in pathlib.Path('build/store-check-home.img').read_bytes()"]);
 extra.splice(-2);
 const offline=await attachStore(['tools/store-fixture.py','--offline']);
 await boot();
 await click(230,344);await sleep(900);await snap('StoreHome');
 await click(925,284);await sleep(800);await snap('StoreDownloads');
 await click(450,284);await sleep(800);await click(450,284);
 await untilLog(/Store\.stx/);
 for(let i=0;i<40;i++){
   await sleep(500);await shot('StoreWait');
   const rgb=fs.readFileSync('build/StoreWait.ppm').subarray(-1152*720*3);
   if(rgb.readUIntBE((510*1152+862)*3,3)===0x0067c0)break;
   assert(i<39,'install confirmation did not render');
 }
 await snap('StoreInspect');
 assert(!log().includes('Store installed'));
 await click(915,514);await untilLog(/Store installed/);
 await sleep(2000);await snap('StoreAdded');
 if(storeBase){
   checkLogo('StoreFront',812,430,64,50);
   checkLogo('StoreOnline',420,260,58,55);
   checkLogo('StoreDownloads',350,260,45,40);
   checkLogo('StoreInspect',435,265,60,55);
   checkLogo('StoreAdded',420,260,58,55);
   await click(925,291);await untilLog(/ELF exit 0\b/);
   await quit();assert.equal(await offline.bridgeDone,0);
   console.log('PASS Statky.img download, cold boot, double-click .deb, offline install and run');
   return;
 }
 await click(302,368);await sleep(700);await click(925,371);await untilLog(/Store installed[\s\S]*Store installed/);await sleep(700);await quit();
 assert.equal(await offline.bridgeDone,0);
 assert.equal((log().match(/Store installed/g)||[]).length,2);
 // Cold boot without the repository. Both binaries must come from the personal disk.
 extra.splice(-2);
 await open();await click(302,318);await snap('StoreLibrary');
 await click(925,291);await untilLog(/ELF exit 0\b/);await sleep(800);
 assert(/Store launch[\s\S]*hello.elf[\s\S]*ELF exit 0\b/.test(log()),log());
 // A console application raises Terminal. Restore the store via its visible edge.
 await click(316,599);await sleep(500);
 await click(925,371);await untilLog(/X11 PutImage bottom row/);await sleep(1000);await snap('StoreXPaint');
 assert(log().includes('X11 PutImage bottom row'),log());
 const rgb=fs.readFileSync('build/StoreXPaint.ppm').subarray(-1152*720*3);
 const top=rgb.indexOf(Buffer.from('39245a'.repeat(400),'hex'));
 assert(top>=0 && top%3===0,'XPaint pixels missing');
 await click(top/3%1152+771,Math.floor(top/3/1152)-23);await sleep(900);
 await click(316,599);await sleep(500);await click(826,291);await sleep(400);await click(925,291);await snap('StoreRemoved');
 await quit();
 assert(log().includes('Store removed') && !/Fault |User exception|STATKY STOP/.test(log()),log());
 console.log('PASS loopback .deb download, store installation, cold boot without source, GNU Hello, XPaint and removal');
}
async function test(){
 if(storeCheck)return storeTest();
 if(persist)return persistenceCheck();
 const glibc=!x11 && process.argv.includes('--glibc') || (!x11 && chromeRuntime && !process.argv.includes('--linux') && !process.argv.includes('--orbit'));
 const chromeProbe=process.argv.includes('--chrome-probe') || glibc;
 if(chromeProbe){
  assert(savedChrome || fs.existsSync(chromeDir+'/chrome'),'Extract the official Linux x86-64 binary first');
  if(!savedChrome)require('child_process').execFileSync(process.execPath,['tools/mkfs.js','build/launch-scratch.img','320','--mbr=2048',
   chromeDir+'/chrome=/chrome']);
 }else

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
 const command=async str=>type([...str].map(c=>c==='.'?'dot':c===' '?'spc':c==='/'?'slash':c==='-'?'minus':c==='='?'equal':c).concat('ret'));
 if(x11){
  await click(650,692);await sleep(650);await command(forkGui?'linux sparse.elf gui':'linux xpaint.elf');
  for(let i=0;i<50;i++){
   await sleep(300);
   if(/X11 PutImage bottom row|ELF exit|Fault |STATKY STOP/.test(fs.readFileSync('build/launch.log','utf8')))break;
  }
  await move(50,50);await snap('XPaint');
  await click(600,350);await sleep(900);await move(50,50);await snap('XPaintNight');
  if(forkGui){
   // Locate the client origin using its first row. New processes cascade.
   const pixels=fs.readFileSync('build/XPaint.ppm').subarray(-1152*720*3);
   const start=pixels.indexOf(Buffer.from('39245a'.repeat(400),'hex'));
   assert(start>=0 && start%3===0,'XPaint top row missing');
   await click(start/3%1152+771,Math.floor(start/3/1152)-23);
   await sleep(800);await snap('ForkReturn');
  }
  await quit();
  const night=fs.readFileSync('build/XPaintNight.ppm');
  assert(night.includes(Buffer.from('bfeaff'.repeat(64),'hex')),'X11 click did not repaint the moon');
  const log=fs.readFileSync('build/launch.log','utf8');
  if(forkGui)assert(/Linux fork parent[\s\S]*Linux exec committed[\s\S]*X11 connected[\s\S]*Application stopped[\s\S]*ELF exit 0\b/.test(log),log);
  assert(log.includes('X11 PutImage bottom row') && !/Fault |User exception|STATKY STOP/.test(log),log);
  const ppm=fs.readFileSync('build/XPaint.ppm');
  let gold=0,water=0;
  for(let k=ppm.length-1152*720*3;k<ppm.length;k+=3){
   const rgb=ppm.readUIntBE(k,3);
   if(rgb===0xff985f)gold++;
   if(rgb===0x172642)water++;
  }
  assert(gold>300 && water>5000,'X11 surface missing from desktop');
  console.log('PASS Linux libxcb, X11 PutImage and desktop pixels');return;
 }
 if(offlineGUI){
  await click(650,692);await sleep(4200);
  await move(50,50);
  if(networked){
   console.log('Checking guest DNS via Statky NetSvc (example.com)...');
   await command('dns example.com');
   for(let i=0;i<50;i++){
    if(fs.readFileSync(previewLog,'utf8').includes('NetSvc DNS '))break;
    await sleep(200);
   }
   await sleep(700);
   if(networkCheck)await snap('StatkyDNS');
  }
  await command('linux /home/chrome --disable-crashpad-for-testing --no-sandbox --no-zygote --single-process --ozone-platform=x11 --disable-gpu');
  if(networked){
   const start=Date.now();
   let last='',next=0;
   console.log('Chrome launch requested. First frame can take several minutes.');
   while(vm.exitCode===null && !vm.signalCode){
    const log=fs.readFileSync(previewLog,'utf8');
    const elapsed=Math.floor((Date.now()-start)/1000);
    const clock=/NetSvc NTP ok/.test(log)?'NTP reply received':/NetSvc link down/.test(log)?'link down':/NetSvc NTP fail/.test(log)?'NTP failed':'NTP unconfirmed';
    const error=log.match(/^(?:Fault |User exception|STATKY STOP|ELF exit|Bad module|X11 request err|.*FATAL:).*$/m);
    const frame=log.includes('X11 PutImage bottom row');
    const stage=error?error[0]:frame?'Chrome drew pixels':log.includes('X11 map win')?'Window mapped':log.includes('X11 connected')?'X11 connected':log.includes('CHROME_VERSION_EXTRA')?'Chrome initializing':log.includes('ELF demand page ready')?'Loading Linux ELF and libraries':'Waiting for terminal';
    const dns=log.includes('NetSvc DNS ok')?'DNS reply received':log.includes('NetSvc DNS failed')?'DNS failed':'DNS unconfirmed';
    const status=stage+' | Statky: '+dns+', '+clock;
    if(status!==last || elapsed>=next){
     console.log('['+elapsed+'s] '+status);
     last=status;next=elapsed+15;
    }
    if(error || frame || elapsed>=360){
     if(!frame && !error)console.warn('No frame after six minutes. Check the serial log.');
     if(networkCheck){
      await snap('ChromeNetwork');await quit();
      assert(frame && !error,'Chrome did not draw successfully');
      assert(log.includes('NetSvc DNS ok'),'No DNS reply in the guest');
      console.log('PASS Statky DNS and Chrome first frame. Linux HTTP is not tested.');
      return;
     }
     console.log('QEMU remains interactive. Close its window to end the preview.');
     if(vm.exitCode===null && !vm.signalCode)await new Promise(resolve=>vm.once('close',resolve));
     return;
    }
    await sleep(1000);
   }
   if(networkCheck)throw Error('QEMU exited before first frame');
   return;
  }
  for(let i=0;i<360;i++){
   await sleep(1000);
   const log=fs.readFileSync('build/launch.log','utf8');
   if(/X11 PutImage bottom row|ELF exit|Fault |User exception|STATKY STOP/.test(log))break;
  }
  await sleep(9000);
  await snap('ChromeOffline');await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert(/[/]chrome[\s\S]*X11 connected[\s\S]*X11 map win[\s\S]*X11 PutImage bottom row/.test(log),
   'Missing Chrome X11 frame. Inspect build/launch.log and build/ChromeOffline.png');
  assert(!/Fault |User exception|STATKY STOP|X11 request err|ELF exit/.test(log),'Chrome failed after launch');
  console.log('Chrome sent pixels. Inspect build/ChromeOffline.png to verify the first-run UI.');return;
 }
 if(glibc){
  await click(650,692);await sleep(650);
  await command('linux hello.elf');await sleep(900);
  await command('linux hello.elf --version');await sleep(900);await snap('GlibcHello');
  const helloLog=fs.readFileSync('build/launch.log','utf8');
  assert.equal((helloLog.match(/ELF exit 0\b/g)||[]).length,2,helloLog);
  assert(!helloLog.includes('ELF exit nonzero'),helloLog);
  const version=process.argv.includes('--chrome-version');
  const label=gui?'ChromeGUI':headless?'ChromeHeadless':version?'ChromeVersion':'GlibcChrome';
  await command('linux /home/chrome'+(gui?' --ozone-platform=x11':headless?' --headless --dump-dom':version?' --version':''));
  for(let n=0;n<240;n++){
   await sleep(500);
   const after=fs.readFileSync('build/launch.log','utf8').slice(helloLog.length);
   if(gui && after.includes('X11 PutImage bottom row'))break;
   if(/ELF exit|Fault |User exception|STATKY STOP|Bad module|Missing Linux/.test(after))break;
  }
  await snap(label);
  await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert(log.includes('/Linux/bin/hello.elf') && log.includes('/chrome') &&
    log.includes('ELF demand page ready') && log.includes('/Linux/lib64/ld-linux-x86-64.so.2'),log);
  assert(!/Fault |User exception|STATKY STOP|Missing Linux interpreter/.test(log),log);
  if(gui){
   const run=log.slice(helloLog.length);
   assert(/X11 connected[\s\S]*X11 PutImage bottom row/.test(run),'Chrome did not paint a complete X11 frame');
   console.log('Chrome submitted X11 pixels. Inspect ChromeGUI.png for browser content.');return;
  }
  if(headless || version){
   const chromeLog=log.slice(helloLog.length);
   assert(/ELF exit 0\b/.test(chromeLog) && !/ELF exit (?!0\b)/.test(chromeLog),chromeLog);
   if(headless){
    console.log('Chrome --headless --dump-dom exited cleanly. Inspect ChromeHeadless.png for DOM output.');return;
   }
   console.log('PASS GNU Hello and Chrome --version exit status');return;
  }
  console.log('PASS GNU Hello (twice); Chrome PT_INTERP only, inspect GlibcChrome.png for loader status');return;
 }
 if(chromeProbe){
  await click(650,692);await sleep(650);
  await command('linux sparse.elf');await sleep(900);
  await command('linux sparse.elf');await sleep(900);
  await command('linux handoff.elf');await sleep(900);
  await command('linux /home/chrome');
  for(let n=0;n<60;n++){
   if(fs.readFileSync('build/launch.log','utf8').includes('Missing Linux interpreter'))break;
   await sleep(300);
  }
  await snap('ChromeProbe');await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert.equal((log.match(/ELF demand page ready/g)||[]).length,3,log);
  assert.equal((log.match(/ELF exit 0\b/g)||[]).length,3,log);
  assert.equal((log.match(/ELF wide segments registered/g)||[]).length,4,log);
  assert(log.includes('/Linux/lib/ld-probe.so') && log.includes('/Linux/lib64/ld-linux-x86-64.so.2'),log);
  assert(log.includes('/chrome') && log.includes('Missing Linux interpreter') && !/Fault |User exception|STATKY STOP/.test(log),log);
  console.log('PASS sparse PIE twice; interpreter handoff; Chrome needs ld-linux');return;
 }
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
  commands.push('linux /home/probe ok','linux /linux/bin/dynmain.elf','linux large.elf','linux large.elf','linux sparse.elf','linux handoff.elf','linux futex.elf','linux identity.elf');
  commands.push('linux complex.elf');
  for(const cmd of commands){await command(cmd);await sleep(450);}
  await snap('Linux');await quit();
  const log=fs.readFileSync('build/launch.log','utf8');
  assert.equal((log.match(/large[.]elf/g)||[]).length,2,log);
  assert.equal((log.match(/Linux exec committed/g)||[]).length,2,log);
  assert.equal((log.match(/Linux fork parent/g)||[]).length,7,log);
  assert(log.includes("Linux spawn committed"),log);
  assert(log.includes('/probe') && log.includes('/Linux/bin/dynmain.elf') && log.includes('/System/Apps/Prism.stx'),log);
  assert.equal((log.match(/ELF exit 0\b/g)||[]).length,commands.length-(commands.includes("linux false")?1:0),log);
  if(commands.includes("linux false"))assert.equal((log.match(/ELF exit 001\b/g)||[]).length,1,log);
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
