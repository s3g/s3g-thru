import assert from 'node:assert/strict';
import fs from 'node:fs';
import {newComposition,validateComposition,POINT_TYPES} from '../src/assets/composer/format.mjs';
import {describeMovePages} from '../src/assets/composer/move-pages.mjs';
import {curveMeta,curveLabel,curveBounds,bindingTarget,pointPayload} from '../src/assets/composer/workspace-model.mjs';
import {PANEL_PARAMETERS} from '../src/assets/composer/catalog.mjs';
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
for(const p of PANEL_PARAMETERS.filter(p=>/^lfo[1-8]_dest$/.test(p.key)))assert.equal(p.max,388);
assert.equal(pointPayload(curve,0,7)[2],27);
console.log('Shared Timing browser: native curve import, strict validation, global labels/bounds, all seven live layouts, unique controls, reserved cells and MIDI destination reachability: PASS');
