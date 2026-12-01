import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import crypto from 'node:crypto';
import {newComposition,validateComposition,parseCompositionJSON,defaultTrig,varyTrack,changeDurationUnit,routeCell,clone} from '../src/assets/composer/format.mjs';
import {sha256,readZip,writeZip,openPack,buildPack,wavInfo,crc32} from '../src/assets/composer/pack.mjs';
for(const data of['','abc','a'.repeat(1000000),'\0\uffff'])assert.equal(sha256(data),crypto.createHash('sha256').update(data).digest('hex'));
assert.equal(crc32(new TextEncoder().encode('123456789')),0xcbf43926);
for(const text of['{"x":1,"x":2}','{"a":{"x":1,"x":2}}','{"a":"\\ud800"}','{"a":1e999}','[1,]','{} garbage','{"x":01}','{"x":"\u0000"}'])assert.throws(()=>parseCompositionJSON(text));
assert.equal(parseCompositionJSON('{"text":"\\ud834\\udd1e"}').text,'𝄞');
const doc=newComposition('Test');validateComposition(doc);const t=doc.clips[0].sequence.tracks[0];t.trigs[0].enabled=true;t.trigs[0].protected=true;t.trigs[0].locks.position=.75;t.trigs[0].locks.duration={unit:'ms',value:500};t.trigs[0].locks.sound={fm_index:40};
// Pick an actual registered key: callers never invent parameter identities.
import{PARAMETERS,PANEL_PARAMETERS}from '../src/assets/composer/catalog.mjs';const lock=PARAMETERS.find(p=>p.lockable);t.trigs[0].locks.sound={[lock.key]:lock.initial};validateComposition(doc);
for(const mutate of[d=>d.clips[0].sequence.tracks[0].rate='1/999',d=>d.clips[0].sequence.tracks[0].trigs[1].step=0,d=>d.clips[0].sequence.tracks[0].trigs[0].burst[0].offset=1,d=>d.clips[0].sequence.tracks[0].trigs[0].locks.duration.value=0,d=>d.clips[0].sequence.tracks[0].trigs[0].locks.sound={algorithm:4},d=>d.clips[0].sequence.tracks[0].trigs[0].locks.velocity=0,d=>d.clips[0].id='__proto__',d=>d.assets.push({id:'bad',name:'bad',file:'../../data.wav'}),d=>d.clips[0].notes.push({timeMs:0,durationMs:1,note:60,velocity:100,engineEntry:99}),d=>d.clips[0].sequence.tracks[0].trigs[0].locks.duration.unit='steps']){const copy=clone(doc);mutate(copy);assert.throws(()=>validateComposition(copy));}
const vary={density:.5,timing:8,accent:.2,spread:.2,seed:10,protect:true};const a=varyTrack(t,vary,125),b=varyTrack(t,vary,125);assert.deepEqual(a,b);assert.deepEqual(a.trigs[0],t.trigs[0]);changeDurationUnit(doc,doc.clips[0],t,'steps');assert.equal(t.trigs[0].locks.duration.value,4);validateComposition(doc);
assert.deepEqual(Array.from({length:8},(_,i)=>routeCell({...t,length:4,path:'horizontal',direction:'ping-pong'},i)),[0,1,2,3,2,1,0,1]);
const blob=await buildPack(doc,new Map());const opened=await openPack(await blob.arrayBuffer());assert.deepEqual(opened.doc,parseCompositionJSON(JSON.stringify(doc)));const bytes=new Uint8Array(await blob.arrayBuffer());bytes[50]^=1;assert.throws(()=>readZip(bytes));assert.throws(()=>writeZip(new Map([['../escape.wav',new Uint8Array(2)]])));
const wave=new Uint8Array(44+128*4),v=new DataView(wave.buffer);const ascii=(at,s)=>{for(let i=0;i<s.length;i++)wave[at+i]=s.charCodeAt(i);};ascii(0,'RIFF');v.setUint32(4,wave.length-8,true);ascii(8,'WAVEfmt ');v.setUint32(16,16,true);v.setUint16(20,1,true);v.setUint16(22,2,true);v.setUint32(24,44100,true);v.setUint32(28,176400,true);v.setUint16(32,4,true);v.setUint16(34,16,true);ascii(36,'data');v.setUint32(40,512,true);for(let i=0;i<128;i++){v.setInt16(44+i*4,Math.sin(i*.2)*30000,true);v.setInt16(46+i*4,Math.cos(i*.2)*20000,true);}const meta=wavInfo(wave);assert.equal(meta.frames,128);assert.equal(meta.waveform.length,256);const hash=sha256(wave),file=`assets/${hash}.wav`;doc.assets.push({id:hash,name:'Test.wav',file,sha256:hash,size:wave.length,...meta});doc.clips[0].sources[0].asset=hash;const audioPack=await buildPack(doc,new Map([[file,wave]]));assert.equal((await openPack(await audioPack.arrayBuffer())).files.get(file).size,wave.length);await assert.rejects(()=>buildPack(doc,new Map()));
if(process.env.THRU_COMPOSER_FIXTURE){const panel=JSON.parse(await fs.readFile(process.env.THRU_COMPOSER_FIXTURE+'.panel.json'));validateComposition(panel.document);assert(panel.document.assets.length>0);const native=await openPack(await fs.readFile(process.env.THRU_COMPOSER_FIXTURE));assert.equal(native.doc.clips.length,1);assert(native.doc.clips[0].extensions.s3gThru.base);const repacked=await buildPack(native.doc,native.files,{portable:false});const restored=await openPack(await repacked.arrayBuffer());assert.deepEqual(restored.doc.clips,native.doc.clips);if(process.env.THRU_COMPOSER_JS_PACK)await fs.writeFile(process.env.THRU_COMPOSER_JS_PACK,new Uint8Array(await repacked.arrayBuffer()));}
console.log('Composer JSON, parameter identities, limits, paths, deterministic variation, durations, ZIP/SHA/CRC corruption, audio and native capsules: PASS');

{
 // A held trig can author mixer locks even though those controls have no
 // ordinary sound-base index. Validate every actual binding, including SLIC.
 const sequence=newComposition('Mixer locks');
 const first=sequence.clips[0].sequence.tracks[0].trigs[0];first.enabled=true;
 for(const p of PANEL_PARAMETERS.filter(p=>p.lockable)){
   for(const value of [p.min,p.max]){first.locks.sound={[p.key]:value};validateComposition(sequence);}
 }
 const mixer={part_level:.75,part_delay:.25,part_reverb:.5,seq_pan_1:-.375,
   seq_eq_low:-3,seq_eq_mid:2,seq_eq_high:-1,seq_eq_freq:1700};
 first.locks.sound={...mixer};first.burst=[{offset:0},{offset:.5,locks:{sound:{part_level:.25,seq_eq_mid:-2}}}];
 validateComposition(sequence);
 const packed=await buildPack(sequence,new Map());const roundtrip=await openPack(await packed.arrayBuffer());
 assert.deepEqual(roundtrip.doc.clips[0].sequence.tracks[0].trigs[0],parseCompositionJSON(JSON.stringify(first)));
 for(const key of Object.keys(mixer)){
   for(const value of [NaN,Infinity,PANEL_PARAMETERS.find(p=>p.key===key).max+1]){
     const bad=clone(sequence);bad.clips[0].sequence.tracks[0].trigs[0].locks.sound[key]=value;
     assert.throws(()=>validateComposition(bad));
   }
   // Accepting a trig lock must not silently accept it as a portable base
   // value, where the codec has a different, explicitly routed representation.
   for(const target of ['clip','part']){const bad=clone(sequence);
     const holder=target==='clip'?bad.clips[0]:bad.clips[0].parts[0];holder.parameters[key]=mixer[key];
     assert.throws(()=>validateComposition(bad));
   }
 }
 for(const key of ['algorithm','undo','made_up_parameter']){const bad=clone(sequence);
   bad.clips[0].sequence.tracks[0].trigs[0].locks.sound={[key]:1};assert.throws(()=>validateComposition(bad));}
 if(process.env.THRU_COMPOSER_FIXTURE){
   const native=await openPack(await fs.readFile(process.env.THRU_COMPOSER_FIXTURE+'.mixer.thrupack'));
   validateComposition(native.doc);
   for(let part=0;part<4;part++){
     const trig=native.doc.clips[0].sequence.tracks[part].trigs[0];
     assert.equal(trig.locks.sound.part_level,.75);assert.equal(trig.locks.sound.seq_eq_freq,1700);
     assert.equal(trig.burst[1].locks.sound.part_level,.25);
   }
   const restored=await openPack(await (await buildPack(native.doc,native.files,{portable:true})).arrayBuffer());
   assert.deepEqual(restored.doc.clips[0].sequence,native.doc.clips[0].sequence);
   const frame=JSON.parse(await fs.readFile(process.env.THRU_COMPOSER_FIXTURE+'.mixer-panel.json'));
   const {validatePanelFrame}=await import('../src/assets/composer/live.mjs');
   assert.equal(validatePanelFrame(frame,{client:frame.client,epoch:frame.epoch},frame.protocol,frame.build),frame);
 }
 console.log('Composer trig mixer locks: complete registry bounds, levels/sends/pan/EQ, Burst overrides, native panel/pack and portable roundtrip, invalid values/keys and base-scope rejection: PASS');
}

{
 const live=newComposition();live.clips[0].parts[0].engine='grains';live.clips[0].parts[0].parameters={travel_enabled:1,travel_attack_rate:-2,live_source:1,live_window:800};live.clips[0].automation=[{target:{type:'source-parameter',index:2,owner:0,take:0},points:[[0,-1],[300,2]]}];validateComposition(live);const archive=await buildPack(live,new Map());const restored=await openPack(await archive.arrayBuffer());assert.equal(restored.doc.clips[0].parts[0].parameters.live_window,800);assert.equal(restored.doc.clips[0].automation[0].target.type,'source-parameter');
 console.log('Travel and Live Memory portable sound parameters and automation: PASS');
}
