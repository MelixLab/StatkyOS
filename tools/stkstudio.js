#!/usr/bin/env node
/* Statky SDK host compiler — analogous to a small Visual Studio command line.
 * Usage:
 *   node tools/stkstudio.js new <dir> --type gui|console|process [--name N]
 *   node tools/stkstudio.js build <dir> [--out file.stx] [--bin <llvm-bin>] [--no-sign]
 * Manifest: statky.json in the project directory.
 */
const fs=require('fs'),path=require('path'),cp=require('child_process');
const root=path.resolve(__dirname,'..');
const argv=process.argv.slice(2);
function opt(name,def){const i=argv.indexOf(name);return i>=0&&i+1<argv.length?argv[i+1]:def;}
function has(name){return argv.includes(name);}
const cmd=argv[0];
function die(msg){console.error('stkstudio: '+msg);process.exit(1);}
function findBin(){
  let b=opt('--bin',process.env.STATKY_LLVM||'');
  if(b)return b;
  const own=path.resolve(root,'..','..','tools_llvm','dist','llvm-mingw-20261215-ucrt-x86_64','bin');
  if(fs.existsSync(path.join(own,'clang.exe')))return own;
  const ndk='D:\\Android\\Sdk\\ndk\\28.2.13676358\\toolchains\\llvm\\prebuilt\\windows-x86_64\\bin';
  if(fs.existsSync(path.join(ndk,'clang.exe')))return ndk;
  return path.dirname(cp.execSync('where clang').toString().trim().split(/\r?\n/)[0]);
}
function run(exe,args){
  const r=cp.spawnSync(exe,args,{stdio:'inherit'});
  if(r.status!==0)die(path.basename(exe)+' failed');
}
function cstr(s){
  let o='"';
  for(const ch of Buffer.from(String(s||''),'utf8')){
    if(ch===34)o+='\\"';else if(ch===92)o+='\\\\';else if(ch===10)o+='\\n';
    else if(ch===13)o+='\\r';else if(ch===9)o+='\\t';else if(ch>=32&&ch<127)o+=String.fromCharCode(ch);
    else o+='\\x'+ch.toString(16).padStart(2,'0');
  }
  return o+'"';
}
const WT={label:'SK_W_LABEL',button:'SK_W_BUTTON',input:'SK_W_INPUT',check:'SK_W_CHECK',
  slider:'SK_W_SLIDER',progress:'SK_W_PROGRESS',list:'SK_W_LIST',group:'SK_W_GROUP',panel:'SK_W_PANEL'};
const AT={none:'SK_ACT_NONE',message:'SK_ACT_MESSAGE',increment:'SK_ACT_INCREMENT',toggle:'SK_ACT_TOGGLE',close:'SK_ACT_CLOSE'};
function genDesign(manifest,design){
  const win=manifest.window||{};
  const W=win.width||design.width||460,H=win.height||design.height||380;
  const ws=design.widgets||[];
  let c='#include "statky_api.h"\n';
  c+='SkDesign g_design = {\n';
  c+=`    SK_DESIGN_MAGIC, 1, ${W}, ${H}, ${cstr(win.title||manifest.name||'Statky App')}, ${(design.bg||0xffffff)}u, ${ws.length}, 0xffffffffu, 0,\n    {\n`;
  ws.forEach((w,i)=>{
    const ty=WT[String(w.type||'label').toLowerCase()]||'SK_W_LABEL';
    const act=AT[String(w.action||'none').toLowerCase()]||'SK_ACT_NONE';
    const flags=(w.primary?1:0)|(w.checked?2:0);
    c+=`        { ${i+1}u, ${ty}, ${w.x|0}, ${w.y|0}, ${w.w|0}, ${w.h|0}, ${cstr(w.text||'')}, ${(w.color||0)}u, ${w.value|0}, ${w.min|0}, ${w.max===undefined?100:w.max|0}, ${act}, ${flags}u },\n`;
  });
  c+='    }\n};\n';
  return c;
}
function newProject(dir,kind,name){
  if(!['gui','console','process'].includes(kind))die('--type must be gui, console or process');
  fs.mkdirSync(path.join(dir,'src'),{recursive:true});
  const title=name||path.basename(dir);
  const manifest={id:'sdk.'+path.basename(dir).toLowerCase(),name:title,version:'1.0.0',type:kind,icon:3,
    privilege:'user',permissions:kind==='gui'?['time']:['files','time'],entry:'src/main.c'};
  if(kind==='gui'){manifest.window={width:420,height:280,title};manifest.design='design.json';
    const design={width:420,height:280,bg:0xffffff,widgets:[
      {type:'label',x:28,y:24,w:220,h:28,text:'Hello ' + title},
      {type:'button',x:28,y:74,w:140,h:40,text:'点我',primary:true,action:'message'}
    ]};
    fs.writeFileSync(path.join(dir,'design.json'),JSON.stringify(design,null,2));
  }
  fs.writeFileSync(path.join(dir,'statky.json'),JSON.stringify(manifest,null,2));
  let main='';
  if(kind==='gui'){
    main=`#include "statky_api.h"
extern SkDesign g_design;
static void on_event(SkDesign *d,u32 id,u32 ev,void *user){
    (void)d;(void)id;(void)ev;(void)user;
}
void app(void){
    stk_run(&g_design,on_event,0);
    stk_exit();
}
`;
  }else if(kind==='console'){
    main=`#include "statky_api.h"
void app(void){
    stk_println("Hello from Statky SDK console program");
    stk_print("ABI via statky.slib: ");
    stk_println(stk_api() ? "OK" : "missing library");
    stk_exit();
}
`;
  }else{
    main=`#include "statky_api.h"
void app(void){
    /* Headless program: no console, no GUI. */
    u32 t=stk_ticks();
    (void)t;
    stk_exit();
}
`;
  }
  fs.writeFileSync(path.join(dir,'src','main.c'),main);
  console.log('Created '+kind+' project: '+dir);
}
function buildProject(dir){
  const mf=path.join(dir,'statky.json');
  if(!fs.existsSync(mf))die('missing '+mf);
  const manifest=JSON.parse(fs.readFileSync(mf,'utf8'));
  const kind=manifest.type||'gui';
  const bin=findBin();
  const out=path.resolve(opt('--out',path.join(dir,'build',manifest.id+'.stx')));
  fs.mkdirSync(path.dirname(out),{recursive:true});
  const gen=path.join(dir,'build','design_gen.c');
  fs.mkdirSync(path.dirname(gen),{recursive:true});
  const objs=[];
  const baseFlags=['--target=i386-none-elf','-march=i586','-Os','-ffreestanding','-fno-pic',
    '-fno-stack-protector','-fno-asynchronous-unwind-tables','-mno-sse','-mno-mmx','-mstack-alignment=4',
    '-DUSER','-fno-builtin','-Wall','-Wextra','-Wno-unused-function','-Wno-unused-parameter',
    '-I'+path.join(root,'sdk'),'-c'];
  const entry=path.join(dir,manifest.entry||'src/main.c');
  if(!fs.existsSync(entry))die('missing entry '+entry);
  const mainObj=path.join(dir,'build','main.o');
  run(path.join(bin,'clang.exe'),baseFlags.concat([entry,'-o',mainObj]));
  objs.push(mainObj);
  objs.push(path.join(root,'build','sdkrt.o'));
  if(kind==='gui'){
    const design=JSON.parse(fs.readFileSync(path.join(dir,manifest.design||'design.json'),'utf8'));
    fs.writeFileSync(gen,genDesign(manifest,design));
    const dObj=path.join(dir,'build','design_gen.o');
    run(path.join(bin,'clang.exe'),baseFlags.concat([gen,'-o',dObj]));
    objs.push(dObj);
  }
  const ld=[ '-m','elf_i386','--build-id=none','-T',path.join(root,'user','layout.ld'),'-e','app',
    '--defsym=image_base=0x4000000','--defsym=entry_point=app',
    '--defsym=module_magic=0x31585453','--defsym=image_limit=0x3e0000',
    '--defsym=font=0xA001000','--defsym=fontcjk=0xA200000','--defsym=fontmono=0xA300000',
    '-o',out.replace(/\.stx$/,'.elf') ].concat(objs);
  const elf=out.replace(/\.stx$/,'.elf');
  run(path.join(bin,'ld.lld.exe'),ld);
  run(path.join(bin,'llvm-objcopy.exe'),['-O','binary',elf,out]);
  if(!has('--no-sign')){
    const priv=manifest.privilege==='admin'?'admin':'user';
    run('python',[path.join(root,'tools','stksign.py'),'sign',out,'--priv',priv]);
  }
  const kb=(fs.statSync(out).size/1024).toFixed(1);
  console.log(`Built ${kind} program: ${out} (${kb} KiB, signed=${!has('--no-sign')})`);
}
if(cmd==='new'){
  const dir=argv[1];if(!dir)die('usage: stkstudio new <dir> --type gui|console|process');
  newProject(path.resolve(dir),opt('--type','gui'),opt('--name',''));
}else if(cmd==='build'){
  const dir=argv[1];if(!dir)die('usage: stkstudio build <dir>');
  buildProject(path.resolve(dir));
}else if(cmd==='help'||!cmd){
  console.log('Statky Studio CLI\n  new <dir> --type gui|console|process [--name name]\n  build <dir> [--out file.stx] [--no-sign]');
}else die('unknown command '+cmd);
