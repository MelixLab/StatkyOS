// Throwaway probe: boot with the same machine as run.ps1, open Pulse, capture
// the processes/services tabs, then stop the critical NetSvc to check the BSOD.
const {spawn}=require('child_process'),fs=require('fs'),readline=require('readline'),assert=require('assert');
const sleep=n=>new Promise(r=>setTimeout(r,n));
let vm,id=0;const pending=new Map();
function send(execute,args={}){
 return new Promise((resolve,reject)=>{
  let n=++id; pending.set(n,msg=>msg.error?reject(Error(JSON.stringify(msg.error))):resolve(msg.return));
  vm.stdin.write(JSON.stringify({execute,arguments:args,id:n})+'\n');
 });
}
async function boot(){
 vm=spawn('qemu/qemu-system-x86_64.exe',['-L','qemu/share','-machine','pc,vmport=on','-accel','tcg','-cpu','qemu64','-m','512','-vga','vmware','-netdev','user,id=n0','-device','rtl8139,netdev=n0','-display','none','-qmp','stdio','-serial','file:build/shot-tm.log','-drive','file=build/Statky.img,format=raw,if=ide,snapshot=on','-boot','c','-drive','file=build/interaction.img,format=raw,if=ide,index=1'],{windowsHide:true});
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
async function click(x,y){await move(x,y);await sleep(60);await btn(true);await sleep(60);await btn(false);await sleep(260);}
async function shot(name){await send('screendump',{filename:'build/'+name+'.ppm'});}
async function quit(){const p=new Promise(r=>vm.once('close',r));await send('quit');await p;}
(async()=>{
 const vol=Buffer.alloc(1024*1024);vol.write('STATKY-ATLAS-01');fs.writeFileSync('build/interaction.img',vol);
 await boot();await sleep(3000);
 await shot('tm-desktop');
 await click(464,669);await sleep(900); // Pulse on the taskbar
 await shot('tm-processes');
 await click(236,236);await sleep(900);await shot('tm-services');
 // Select 网络服务 (row 4) and stop the service from the toolbar button.
 await click(450,300);await sleep(300);await shot('tm-service-selected');
 await click(900,168);await sleep(1500);await shot('tm-bsod');
 await quit();
 console.log('shots ready');
})().catch(e=>{console.error(e);vm?.kill();process.exitCode=1});
