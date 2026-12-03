import assert from 'node:assert/strict';
import fs from 'node:fs';
import {newComposition,clone} from '../src/assets/composer/format.mjs';
import {describeMovePages,modulationInfo} from '../src/assets/composer/move-pages.mjs';
const engines=['motion','lanes','grains','cutups','sample','slices','glitch','weave','wavesets','prism','morph','texture','formant','stochastic','pulsar','table','scanned','fm','noise','reson','partials','lowform','bore'];
const clip=newComposition().clips[0],catalog=JSON.parse(fs.readFileSync(new URL('../controllers/midi/lfo-destinations.json',import.meta.url)));
for(const engine of engines){
 const c=clone(clip);c.parts[0].engine=engine;
 let pages=describeMovePages(c,0,120,{__sequenceStepActive:true,seq_duration_mode:1});
 for(const title of ['TRIG','BURST'])assert(pages.some(p=>p.title===title),engine+' '+title);
 for(const[key,id]of [['seq_note',302],['seq_vel',303],['seq_trig_time_ms',304]])assert.equal(modulationInfo(key,0)?.dest,id,engine+' '+key);
 assert.equal(modulationInfo('seq_slice',0)?.dest,engine==='slices'?301:undefined);assert.equal(modulationInfo('seq_trig_gate',0),null);
 describeMovePages(c,0,120,{__sequenceStepActive:true,seq_duration_mode:0});assert.equal(modulationInfo('seq_trig_gate',0)?.dest,305);assert.equal(modulationInfo('seq_trig_time_ms',0),null);
 c.mode='single';delete c.sequence;c.parts=c.parts.slice(0,1);describeMovePages(c,0);assert.equal(modulationInfo('seq_note',0),null);
}
for(const[engine,keys,settings]of [
 ['reson',['reson_tune'],{}],['lowform',['lowform_tune','lowform_texture_attack'],{lowform_texture_type:1,lowform_texture_level:50}],['fm',['fm_impact','fm_hardness'],{fm_mode:1,fm_impact:50}],
 ['noise',['noise_tune','noise_band_1','noise_band_32'],{noise_type:0,noise_count:32}],['partials',['partials_tune','partials_band_1','partials_band_32'],{partials_type:0,partials_count:32}],
 ['scanned',['scanned_pick','scanned_hit','scanned_impact','scanned_hardness'],{scanned_art:1}],['glitch',['glitch_jump','glitch_repeats','glitch_pulses','glitch_rotate'],{glitch_mode:2}],['texture',['texture_group'],{texture_mode:1}],['motion',['segment_repeats'],{motion_sound:3}],['pulsar',['pulsar_burst'],{}]
]){
 const c=clone(clip);c.parts[0].engine=engine;c.mode='single';c.parts=c.parts.slice(0,1);delete c.sequence;describeMovePages(c,0,120,settings);
 for(const key of keys)assert.equal(modulationInfo(key,0)?.dest,catalog.find(d=>d.key===key).id,key);
}
const c=clone(clip);c.parts[0].engine='fm';describeMovePages(c,0,120,{fm_mode:0});assert.equal(modulationInfo('fm_impact',0),null);
c.parts[0].engine='noise';describeMovePages(c,0,120,{noise_type:0,noise_count:4});assert.equal(modulationInfo('noise_band_5',0),null);
c.parts[0].engine='partials';describeMovePages(c,0,120,{partials_type:2,partials_count:8});assert.equal(modulationInfo('partials_band_9',0),null);
console.log('Browser LFO integration: 23 engines, real TRIG/BURST panels, TIME/STEP, curated targets and unavailable controls: PASS');

const {sequencePlayingSlice}=await import('../src/assets/composer/sequence-slices.mjs');
const liveFrame={activeClip:3,focus:0,document:{clips:[clone(clip)]},sampleMarkers:[{file:[{position:0,label:'A'},{position:.37,label:'B'}]}]};
liveFrame.document.clips[0].parts[0].engine='slices';liveFrame.document.clips[0].parts[0].parameters.slice_region_mode=2;
const readout={clip:3,part:0,step:-1,hit:{serial:'7',values:[4,1,2,2,.37,.37,1,72,90,250]}};
assert.equal(sequencePlayingSlice(liveFrame,readout).number,2);assert.equal(sequencePlayingSlice(liveFrame,readout).label,'B');assert.equal(sequencePlayingSlice(liveFrame,readout).start,.37);
assert.equal(sequencePlayingSlice(liveFrame,{...readout,part:1}),null);assert.equal(sequencePlayingSlice(liveFrame,{...readout,clip:2}),null);assert.equal(sequencePlayingSlice(liveFrame,{...readout,hit:{...readout.hit,serial:'0'}}),null);
assert.equal(sequencePlayingSlice(liveFrame,{...readout,hit:{serial:'8',values:[4,1,9,2,0,0,1,60,90,250]}}),null);
console.log('Browser live slice waveform: actual hit data without step selection, labels and stale-context rejection: PASS');

// Browser DEST uses the native availability list, preserving full names and
// grouping it by the actual target's menus rather than the current edit part.
const selectorClip=clone(clip);selectorClip.parts[0].engine='slices';selectorClip.parts[1].engine='reson';
const lfos=Array.from({length:8},()=>[0,0,0,1,.5,0,0,10,0,0,-1,0]);
const resonTune=catalog.find(d=>d.key==='reson_tune').id;
lfos[0][0]=resonTune;lfos[0][9]=1;
let picker=describeMovePages(selectorClip,0,120,{__lfos:lfos,__lfoAllowed:[0,resonTune,302,303,304]});
let dest=picker.find(p=>p.title==='LFO').cells[2];assert(dest.choices.some(c=>c[0]===resonTune&&c[1]==='RESON / Transpose'&&c[2]==='RESON'));assert(dest.choices.some(c=>c[0]===302&&c[2]==='TRIG / BURST'));
picker=describeMovePages(selectorClip,0,120,{__lfos:lfos,__lfoAllowed:[0,302]});dest=picker.find(p=>p.title==='LFO').cells[2];assert(dest.choices.some(c=>c[0]===resonTune&&c[2]==='Unavailable'&&c[3]));
console.log('Browser DEST: expanded full names, target-aware menu groups, and retained unavailable routes: PASS');
