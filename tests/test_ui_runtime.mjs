import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath,pathToFileURL} from 'node:url';
import {runtimeUiFiles,stageRuntimeUi,verifyRuntimeUi} from '../scripts/stage-ui.mjs';
const repo=fileURLToPath(new URL('../',import.meta.url));
const temp=fs.mkdtempSync(path.join(os.tmpdir(),'thru-ui-runtime-'));
try{
 const stage=path.join(temp,'stage');fs.mkdirSync(stage);
 const expected=stageRuntimeUi(stage);assert.equal(verifyRuntimeUi(stage),2);
 assert.deepEqual(runtimeUiFiles(),expected,'Staging must be deterministic');
 for(const [name,text] of expected)assert.equal(fs.readFileSync(path.join(stage,name),'utf8'),text);
 const midi=[...expected.keys()].find(n=>n.startsWith('assets/ui/midi-map.'));
 // Verify the payload, rather than only checking that an import path exists.
 fs.appendFileSync(path.join(stage,midi),'\n// stale content');assert.throws(()=>verifyRuntimeUi(stage),/content mismatch/);
 stageRuntimeUi(stage);
 // A change to a dependency must get a new import identity without renaming ui.js.
 const source=path.join(temp,'source');fs.mkdirSync(source);
 fs.writeFileSync(path.join(source,'ui.js'),"import {a} from './a.mjs';\n");
 fs.writeFileSync(path.join(source,'a.mjs'),"export {b as a} from './b.mjs';\n");
 fs.writeFileSync(path.join(source,'b.mjs'),'export const b=1;\n');
 const first=runtimeUiFiles(source);fs.writeFileSync(path.join(source,'b.mjs'),'export const b=2;\n');
 const second=runtimeUiFiles(source);assert.notEqual(first.get('ui.js'),second.get('ui.js'),'Transitive dependency cache invalidation');
 // A genuine pre-Warps namespace is cached before the new UI is loaded. Replace
 // the stable file on disk as an installer would; the old import must stay old.
 const original=fs.readFileSync(path.join(repo,'src/midi-map.mjs'),'utf8');
 const oldFile=path.join(stage,'midi-map.mjs');
 // Keep the complete module API, removing the newly introduced registry entries.
 const legacy=original.replace(/export const MIDI_PARAMETERS\s*=\s*(\[[\s\S]*?\]);/,(_,json)=>'export const MIDI_PARAMETERS = '+JSON.stringify(JSON.parse(json).filter(p=>!p.key.startsWith('warp')))+';');
 assert.notEqual(legacy,original,'Pre-update fixture must omit Warps');fs.writeFileSync(oldFile,legacy);
 let ui=expected.get('ui.js').replace(/import \* as moveConstants[^;]+;/,'const moveConstants={};').replace(/import \* as moveInputFilter[^;]+;/,'const moveInputFilter={setLED(){},setButtonLED(){}};').replace(/import \* as os[^;]+;/,'const os={};');
 ui+=`\nglobalThis.__menuProbe={init:globalThis.init,run(onlyAction){
  let draws=0;
  for(let mode=0;mode<8;mode++)for(let algorithm=0;algorithm<22;algorithm++)for(const playing of [false,true])for(const action of ['main','menu','captureMenu']){
   if(onlyAction&&action!==onlyAction)continue;
   Object.assign(state,{view:'main',algorithm,splitEnabled:[1,2,3,4,6].includes(mode),quadMode:mode===3||mode===6,sharedDual:mode===2,bankMode:mode===4,splitFocus:0,lane:1,activeClip:0,clipPlaying:playing,clipRecording:false,recording:false,editorReady:true,shiftHeld:false,deleteHeld:false,focusButtonHeld:false,performanceArmed:false,performanceVisible:false,settingsPage:0,pageReturn:null,pageDestinationReturn:null,fxMenuReturn:false});
   PARAMS.algorithm.value=algorithm;PARAMS.split_mode.value=mode;
   Object.assign(sequenceUi,{active:mode===6,held:false,pad:-1});sequenceSoundUi.data=null;layersUi.active=mode===5;layersUi.returnView=null;layersUi.focus=0;
   if(action==='captureMenu')globalThis.onMidiMessageInternal([0xb0,52,127]);
   globalThis.onMidiMessageInternal([0xb0,action==='main'?3:50,127]);
   if(state.view!==(action==='captureMenu'?'pages':'settings'))throw Error('Wrong menu '+mode+' '+algorithm+' '+action);
   if(action==='main'&&currentSettingsPage().title!=='TIMING')throw Error('Timing shortcut lost');
   draw();draws++;
   if(state.clipPlaying!==playing||state.activeClip!==0||state.recording)throw Error('Menu changed playback');
  }
  const pages=parameterPages();for(const page of pages.filter(p=>p.warpOverview||p.warpPass!==undefined)){
   state.view='settings';state.settingsPage=pages.indexOf(page);draw();draws++;
  }
  if(!PARAMS.warp1_type||!thruMidi.MIDI_BY_KEY.has('warp1_type'))throw Error('Cached MIDI registry');
  return draws;
 }};\n`;
 fs.writeFileSync(path.join(stage,'probe.mjs'),ui);
 fs.writeFileSync(path.join(stage,'baseline.mjs'),ui.replace('./'+midi,'./midi-map.mjs'));
 const harness=`import * as std from 'std';\nimport * as cached from './midi-map.mjs';\nif(cached.MIDI_BY_KEY.has('warp1_type'))throw Error('Old cache not primed');\nconst f=std.open(${JSON.stringify(oldFile)},'w');f.puts(${JSON.stringify(original)});f.close();\nconst again=await import('./midi-map.mjs');if(again.MIDI_BY_KEY.has('warp1_type'))throw Error('Cache simulation failed');\nglobalThis.host_module_get_param=()=>'';globalThis.host_module_set_param=()=>{};globalThis.host_module_set_param_blocking=()=>{};\nglobalThis.host_exit_module=()=>{throw Error('Unexpected module exit');};\nglobalThis.clear_screen=()=>{};globalThis.print=()=>{};globalThis.fill_rect=()=>{};\nawait import('./baseline.mjs');globalThis.__menuProbe.init();for(const action of ['main','menu','captureMenu']){let failed=false;try{globalThis.__menuProbe.run(action);}catch(error){failed=error instanceof TypeError&&/value|undefined/.test(String(error));}if(!failed)throw Error('Cached-map crash not reproduced for '+action);}
await import('./probe.mjs');globalThis.__menuProbe.init();const count=globalThis.__menuProbe.run();console.log('PASS: '+count+' menu drawings with a cached pre-Warps MIDI map');\n`;
 const nodeHarness=harness.replace("import * as std from 'std';","import fs from 'node:fs';").replace(/const f=std\.open\([\s\S]*?f\.close\(\);/,'fs.writeFileSync('+JSON.stringify(oldFile)+','+JSON.stringify(original)+');');
 fs.writeFileSync(path.join(stage,'node.mjs'),nodeHarness);
 const run=spawnSync(process.execPath,[path.join(stage,'node.mjs')],{encoding:'utf8',timeout:60000});
 assert.equal(run.status,0,run.stderr||run.stdout);assert.match(run.stdout,/PASS: 1061 menu drawings/);
 if(process.env.S3G_THRU_QUICKJS){fs.writeFileSync(oldFile,legacy);fs.writeFileSync(path.join(stage,'qjs.mjs'),harness);
  const qjs=spawnSync(process.env.S3G_THRU_QUICKJS,['-m',path.join(stage,'qjs.mjs')],{encoding:'utf8',timeout:60000});
  assert.equal(qjs.status,0,qjs.stderr||qjs.stdout);assert.match(qjs.stdout,/PASS: 1061 menu drawings/);assert.equal(qjs.stderr,'');console.log('QuickJS cached-upgrade menu paths: PASS');
 }
 console.log('UI packaging: deterministic/transitive fingerprints, tamper rejection, cached pre-Warps upgrade and all three menu paths across 8 modes / 22 engines / stopped and playing: PASS');
}finally{fs.rmSync(temp,{recursive:true,force:true});}
