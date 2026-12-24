// Hardware smoke test. Start a new emulator with no network or host disks.
const {spawn}=require('node:child_process');
const fs=require('node:fs');
const [exe,...args]=process.argv.slice(2);
if(!exe)throw Error('Run via run.ps1 -Test');
const vm=spawn(exe,[...args,'-display','none','-serial','mon:stdio'],{windowsHide:true});
let log='',sent=false,ok=false;
vm.stderr.pipe(process.stderr);
vm.stdin.on('error',()=>{});
vm.stdout.on('data',data=>{
    log+=data;
    if(!sent && log.includes('Isolation 3/3') && log.includes('Desktop frame')){
        sent=true;
        vm.stdin.write('\x01c');
        setTimeout(()=>vm.stdin.write('screendump build/desktop.ppm\nsendkey tab\n'),950);
        setTimeout(()=>vm.stdin.write('sendkey a\n'),1500);
        setTimeout(()=>vm.stdin.write('screendump build/notes.ppm\n'),2200);
        setTimeout(()=>vm.stdin.write('quit\n'),2850);
    }
});
const deadline=setTimeout(()=>vm.kill(),20000);
vm.on('close',code=>{
    clearTimeout(deadline);
    fs.writeFileSync('build/smoke.log',log);
    ok=code===0 && sent && log.includes('Notes IPC') &&
       !/Unexpected user fault|Kernel fault/.test(log);
    console.log(ok?'PASS: desktop, three isolation checks and Notes IPC':'FAIL: see build/smoke.log');
    process.exitCode=ok?0:1;
});

