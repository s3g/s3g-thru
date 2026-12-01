import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {stageRuntimeUi} from '../scripts/stage-ui.mjs';
const temp=fs.mkdtempSync(path.join(os.tmpdir(),'thru-menu-workload-'));
try{
 stageRuntimeUi(temp);
 let source=fs.readFileSync(path.join(temp,'ui.js'),'utf8')
  .replace(/import \* as moveConstants[^;]+;/,'const moveConstants={};')
  .replace(/import \* as moveInputFilter[^;]+;/,'const moveInputFilter={};')
  .replace(/import \* as os[^;]+;/,'const os={};');
 const pre="let rectangles=0,texts=0;globalThis.host_module_get_param=()=>'';globalThis.host_module_set_param=()=>{};globalThis.host_module_set_param_blocking=()=>{};globalThis.clear_screen=()=>{};globalThis.print=()=>{texts++;};globalThis.fill_rect=()=>{rectangles++;};\n";
 const probe=String.raw`
globalThis.init();
Object.assign(state,{view:'settings',splitEnabled:true,quadMode:true,sharedDual:false,bankMode:false,splitFocus:0,algorithm:4,activeClip:0,editorReady:true,clipPlaying:true,clipRecording:false,recording:false,modeRequest:null,focusButtonHeld:false,performanceVisible:false,performanceArmed:false,shiftHeld:false,deleteHeld:false,actionMessageTicks:0,messageTicks:0,savedTicks:0,saveStatus:0,ticks:0});
let frame=0,clock=500000;const realNow=Date.now;Date.now=()=>clock;
const lanes=()=>Array.from({length:4},(_,p)=>[p===0?Math.floor(frame/4)%16:-1,16,4,p===0?1:0,0]);
const data=()=>({active:1,clip:0,edit:0,playing:1,held:-1,step:0,child:0,length:16,lanes:lanes(),steps:Array.from({length:16},()=>[1,.5]),values:[]});
Object.assign(sequenceUi,{active:true,held:false,pad:-1,data:data(),ownerClip:-1,ownerPart:-1,cursorLedPad:-1});layersUi.active=false;lfoUi.live={owner:0,v:[]};PARAMS.split_mode.value=6;PARAMS.algorithm.value=4;PARAMS.seq_type.value=0;PARAMS.midi_sync_source.value=0;PARAMS.warp_enabled.value=0;PARAMS.warp1_type.value=1;
let warp=warpValues({warp1_type:1,warp1_shape:1.71});
globalThis.host_module_get_param=key=>{reads.push(key);if(!key.startsWith('ui_poll_'))return '';const group=key.slice(8),values=group==='fast'?{clip_bank_state:'0,-1,1,0',seq_cursor_state:[1,0,1,...lanes().flat()].join(','),clip_state:'0,1,0,0,2000,0,0,1000,0,1,12000,4000,120,0'}:group==='sequence'?{seq_state:JSON.stringify(data())}:group==='warps'?{warp_state:JSON.stringify({v:1,clip:0,swing:50,values:warp})}:{};return JSON.stringify({v:1,values});};
const reads=[];const writes=[];globalThis.host_module_set_param=globalThis.host_module_set_param_blocking=(key,value)=>{writes.push([key,value]);if(key==='warp_enabled')warp[0]=Number(value);};
uiPolling.cache.clear();Object.assign(uiPolling,{supported:true,lastFrame:-Infinity,editorPending:false});state.settingsPage=parameterPages().findIndex(p=>p.timing);
const initialBuilds=parameterPageCache.builds;const start=realNow();const sections=[];let section=start;
for(frame=0;frame<200;frame++){
 clock+=20;
 if(frame===40)globalThis.onMidiMessageInternal([0xb0,77,8]);
 if(frame===80)globalThis.onMidiMessageInternal([0xb0,77,120]);
 const queries=reads.length;globalThis.tick();if(reads.slice(queries).filter(k=>k.startsWith('ui_poll_')).length>2)throw Error('Snapshot budget exceeded frame '+frame+': '+reads.slice(queries).join(','));
 if([39,79,119,199].includes(frame)){const t=realNow();sections.push(t-section);section=t;}
 if(sequenceUi.cursorLedPad!==(3-Math.floor(Math.floor(frame/4)%16/8))*8+Math.floor(frame/4)%8)throw Error('Cursor changed at '+frame);
}
Date.now=realNow;
if(parameterPageCache.builds-initialBuilds>1)throw Error('Unchanged Timing menu rebuilt during playback');
if(JSON.stringify(writes.filter(([k])=>k==='warp_enabled'))!==JSON.stringify([['warp_enabled','1'],['warp_enabled','0']]))throw Error('Warp toggles did not reach native controls');
if(writes.some(([k])=>['tempo_bpm','tempo_swing','seq_rate','clip_playing'].includes(k)))throw Error('Read-only navigation changed transport');
console.log('Timing workload PASS');
console.log(JSON.stringify({milliseconds:realNow()-start,sections,menuBuilds:typeof parameterPageCache==='undefined'?'uncached':parameterPageCache.builds,warpWrites:writes.filter(([k])=>k==='warp_enabled'),otherClockWrites:writes.filter(([k])=>['tempo_bpm','tempo_swing','seq_rate','clip_playing'].includes(k)),rectangles,texts}));

// The same cadence and snapshot path must also protect keyboard-only free play.
const background=[];Date.now=()=>clock;
for(let mode=0;mode<8;mode++)for(const playing of [false,true]){
 globalThis.host_module_get_param=()=>'';globalThis.init();
 Object.assign(state,{view:'settings',algorithm:4,splitEnabled:[1,2,3,4,6].includes(mode),quadMode:mode===3||mode===6,sharedDual:mode===2,bankMode:mode===4,splitFocus:0,lane:1,activeClip:0,clipPlaying:playing,clipRecording:false,recording:false,editorReady:true,focusButtonHeld:false,performanceVisible:false,performanceArmed:false,actionMessageTicks:0,messageTicks:0,savedTicks:0,saveStatus:0});
 PARAMS.algorithm.value=4;PARAMS.split_mode.value=mode;sequenceUi.active=mode===6;layersUi.active=mode===5;
 lfoUi.live={owner:0,v:[]};lfoUi.visible=false;warpDisplayCache.visible=false;mixerUi.visible=false;
 state.settingsPage=parameterPages().findIndex(p=>p.title==='ENGINE');
 uiPolling.supported=true;uiPolling.lastFrame=-Infinity;uiPolling.cache.clear();let queries=0;
 globalThis.host_module_get_param=key=>{queries++;return key.startsWith('ui_poll_')?JSON.stringify({v:1,values:{clip_bank_state:'0,-1,'+Number(playing)+',0'}}):'';};
 const ticks=state.ticks;
 for(let i=0;i<500;i++){clock+=2;globalThis.tick();}
 const frames=state.ticks-ticks;if(frames<62||frames>63||queries>129)throw Error('Unbounded free-play UI '+mode+' '+playing+' '+frames+'/'+queries);
 background.push({mode,playing,frames,queries});
}
Date.now=realNow;console.log('All-mode background cadence PASS: '+JSON.stringify(background));

// A single busy/empty/malformed first read must not permanently enable the
// legacy scalar adapter. Include transport latency rather than no-op getters.
for(const bad of ['', '{broken', JSON.stringify({v:1,values:{invalid:42}})]){
 globalThis.host_module_get_param=()=>'';globalThis.init();
 clock=2000000;frame=0;Date.now=()=>clock;
 Object.assign(state,{view:'settings',algorithm:4,splitEnabled:true,quadMode:true,sharedDual:false,bankMode:false,splitFocus:0,lane:1,activeClip:0,clipPlaying:true,clipRecording:false,recording:false,editorReady:true,focusButtonHeld:false,performanceVisible:false,performanceArmed:false,actionMessageTicks:0,messageTicks:0,savedTicks:0,saveStatus:0});
 PARAMS.algorithm.value=4;PARAMS.split_mode.value=6;PARAMS.seq_type.value=0;PARAMS.warp_enabled.value=0;PARAMS.midi_sync_source.value=0;
 Object.assign(sequenceUi,{active:true,held:false,pad:-1,data:data(),ownerClip:-1,ownerPart:-1});layersUi.active=false;lfoUi.live={owner:0,v:[]};
 Object.assign(uiPolling,{supported:null,lastFrame:-Infinity,editorPending:false});uiPolling.cache.clear();
 state.settingsPage=parameterPages().findIndex(p=>p.timing);resetUiTiming();let fast=0,scalar=0,queryCount=0;
 globalThis.host_module_get_param=key=>{
  clock+=3;queryCount++;
  if(key==='ui_poll_fast'){
   fast++;if(fast===1||fast===80)return bad;
   return JSON.stringify({v:1,values:{clip_bank_state:'0,-1,1,0',seq_cursor_state:[1,0,1,...lanes().flat()].join(','),clip_state:'0,1,0,0,2000,0,0,1000,0,1,12000,4000,120,0'}});
  }
  if(key.startsWith('ui_poll_'))return JSON.stringify({v:1,values:{}});
  if(key!=='naming_labels')scalar++;return '';
 };
 for(frame=0;frame<200;frame++){clock+=20;globalThis.tick();}
 if(uiPolling.supported!==true||fast!==200||scalar!==0||queryCount>402)throw Error('A transient read selected scalar sweeps: '+JSON.stringify({fast,scalar,queryCount,supported:uiPolling.supported}));
 if(uiTiming.gap>50||uiTiming.slow)throw Error('Transient response caused a long refresh gap: '+JSON.stringify(uiTiming));
 console.log('First/mid snapshot failure recovery PASS: '+JSON.stringify({fast,scalar,queryCount,gap:uiTiming.gap,slow:uiTiming.slow}));
}
Date.now=realNow;
`;
 const file=path.join(temp,'workload.mjs');fs.writeFileSync(file,pre+source+probe);
 const runtimes=[[process.execPath,[]]];
 if(process.env.S3G_THRU_QUICKJS)runtimes.push([process.env.S3G_THRU_QUICKJS,['-m']]);
 for(const [runtime,args]of runtimes){
  const run=spawnSync(runtime,[...args,file],{encoding:'utf8',timeout:30000});
  assert.equal(run.status,0,run.stderr||run.stdout);assert.match(run.stdout,/Timing workload PASS/);
  console.log(path.basename(runtime)+': '+run.stdout.trim());
 }
}finally{fs.rmSync(temp,{recursive:true,force:true});}
