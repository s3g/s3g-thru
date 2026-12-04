import assert from 'node:assert/strict';
import fs from 'node:fs';
import {newComposition,validateComposition,POINT_TYPES} from '../src/assets/composer/format.mjs';
import {describeMovePages} from '../src/assets/composer/move-pages.mjs';
import {curveMeta,curveLabel,curveBounds,bindingTarget,pointPayload} from '../src/assets/composer/workspace-model.mjs';
import {PANEL_PARAMETERS} from '../src/assets/composer/catalog.mjs';
import {ClipWorkspace} from '../src/assets/composer/workspace.mjs';
const source=process.argv[2];const doc=source?JSON.parse(fs.readFileSync(source,'utf8')):newComposition();
if(!source)doc.clips[0].automation=[{target:{type:'timing',key:'tempo_bpm',index:0,owner:0,take:0},points:[[0,90],[1000,180]]}];
validateComposition(doc);assert.equal(POINT_TYPES.indexOf('timing'),27);
const curve=doc.clips[0].automation.find(c=>c.target.type==='timing');assert(curve);assert.equal(curveMeta(curve.target).key,'tempo_bpm');assert.match(curveLabel(curve.target),/^Global timing.*Tempo/);assert.equal(curveBounds(curve).max,999);
for(const [path,value]of [['owner',1],['index',1],['key','speed']]){const invalid=structuredClone(doc);invalid.clips[0].automation.find(c=>c.target.type==='timing').target[path]=value;assert.throws(()=>validateComposition(invalid));}
for(const bpm of[0,1000,NaN]){const invalid=structuredClone(doc);invalid.clips[0].automation.find(c=>c.target.type==='timing').points[0][1]=bpm;assert.throws(()=>validateComposition(invalid));}
for(const mode of ['single','split','shared-dual','quad','bank','layers','sequence']){
 const c=newComposition().clips[0];c.mode=mode;c.parts.length=['single','layers'].includes(mode)?1:['quad','sequence'].includes(mode)?4:2;
 const pages=describeMovePages(c,0,123),timing=pages.filter(p=>p.title==='TIMING');assert.equal(timing.length,1,mode);assert(timing[0].global&&timing[0].category===3);assert.equal(timing[0].cells[0].value,123);assert.equal(timing[0].cells[3],null);
 const keys=pages.flatMap(p=>p.keys);for(const key of ['tempo_bpm','tempo_swing','midi_sync_source','launch_quantize','pattern_fade_lookahead'])assert.equal(keys.filter(k=>k===key).length,1,mode+': '+key);
 const loop=pages.find(p=>p.title==='PERF LOOP');assert.deepEqual(loop.keys,['clip_rate','clip_timing','clip_record_mode','clip_clear_recording',null,null,null,null]);
 const locked=describeMovePages(c,0,123,{midi_sync_source:1,midi_sync_transport:1});assert.equal(locked.find(p=>p.title==='TIMING').cells[3].key,'midi_sync_transport');
 if(mode==='sequence')assert.equal(pages.find(p=>p.title==='SEQ LANE').keys[6],null);
}
const lfoCatalog=JSON.parse(fs.readFileSync(new URL('../controllers/midi/lfo-destinations.json',import.meta.url),'utf8'));
assert.equal(lfoCatalog[388].key,'tempo_bpm');
for(const p of PANEL_PARAMETERS.filter(p=>/^lfo[1-8]_dest$/.test(p.key)))assert.equal(p.max,lfoCatalog.length-1);
assert.equal(pointPayload(curve,0,7)[2],27);
console.log('Shared Timing browser: native curve import, strict validation, global labels/bounds, all seven live layouts, unique controls, reserved cells and MIDI destination reachability: PASS');


// The menu can render before Move publishes its recording routes.
const armButtons=[];
const documentBefore=globalThis.document;
globalThis.document={
 createElement:()=>({dataset:{},setAttribute(key,value){this[key]=value;}}),
 querySelectorAll:()=>armButtons.filter(button=>button.dataset.automationArm!==undefined),
};
try {
 const fields={'clip-arm-count':{},'clip-arm-all':{checked:true}};
 let focus=1,editingTrig=false;
 const sent=[];
 const workspace=Object.assign(Object.create(ClipWorkspace.prototype),{
  $:id=>fields[id],api:{hasStep:()=>editingTrig},frame:()=>({focus}),
  arms:new Set(),armControls:new WeakMap(),allArmed:true,bindings:new Map(),
  send:(...args)=>sent.push(args),
 });
 const parameter=key=>PANEL_PARAMETERS.find(p=>p.key===key);
 const mount=key=>{
  const buttons=[];
  workspace.armControl(parameter(key),{append(...elements){buttons.push(...elements);armButtons.push(...elements);}});
  return buttons;
 };
 const tempo=mount('tempo_bpm'),rate=mount('lfo1_rate'),clock=mount('midi_sync_source');
 workspace.drawArms();
 assert.deepEqual(workspace.binding(parameter('tempo_bpm')),bindingTarget([parameter('tempo_bpm').id,27,0,0]));
 assert(tempo.every(button=>!button.hidden));
 assert(rate.every(button=>button.hidden));
 assert(clock.every(button=>button.hidden));
 workspace.bindings.set(parameter('lfo1_rate').id,{type:'pooled-lfo',index:3,owner:0,take:0});
 workspace.drawArms();
 assert(rate.every(button=>!button.hidden));
 assert(clock.every(button=>button.hidden));
 tempo[0].onclick();
 assert.deepEqual(sent.at(-1),['arm',[0,parameter('tempo_bpm').id,1],'arm:0:'+parameter('tempo_bpm').id]);
 focus=3;
 workspace.drawArms();
 assert.equal(tempo[0]['aria-pressed'],'true');
 editingTrig=true;
 workspace.drawArms();
 assert(tempo.every(button=>button.hidden));
 assert(rate.every(button=>button.hidden));
 editingTrig=false;
 workspace.drawArms();
 assert(tempo.every(button=>!button.hidden));
 assert(rate.every(button=>!button.hidden));
} finally {
 if(documentBefore===undefined)delete globalThis.document;else globalThis.document=documentBefore;
}
console.log('Browser recording arms: immediate global tempo, late native routes, unsupported controls, part changes and trig context: PASS');
