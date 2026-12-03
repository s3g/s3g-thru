import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileWarp,warpValues,WARP_CYCLES} from '../src/assets/composer/warps.mjs';
import {StepClock,ClipClock,swingPhase,swingClip,warpCycleSwing} from '../src/assets/composer/clock.mjs';
import {newComposition,validateComposition,MODES} from '../src/assets/composer/format.mjs';
import {describeMovePages} from '../src/assets/composer/move-pages.mjs';
const near=(a,b,e=1e-5)=>assert(Math.abs(a-b)<e,`${a} != ${b}`);
const settings={warp_enabled:1,warp_cycle:2,warp1_type:1,warp1_shape:1.71,warp1_mix:.8,warp2_type:2,warp2_from:.5,warp2_mix:.15};
const values=warpValues(settings),map=compileWarp(values);
for(let x=-8;x<20;x+=.0137)near(map.map(map.map(x),true),x,2e-5);
for(const span of[37,325,700,2000,2345])for(let n=0;n<=100;n++){const x=span*n/100;near(map.clip(map.clip(x,span,500),span,500,true),x,1e-4);}
for(const mode of MODES){const clip=newComposition().clips[0];clip.mode=mode;clip.parts=Array.from({length:['single','layers'].includes(mode)?1:['quad','sequence'].includes(mode)?4:2},()=>({engine:'sample',root:60,parameters:{}}));
 const pages=describeMovePages(clip,0,120,settings);assert.equal(pages.filter(p=>/^WARP [1-4]$/.test(p.title)).length,4);assert.equal(pages.filter(p=>p.title==='WARP VIEW').length,1);
 const timing=pages.find(p=>p.title==='TIMING');assert.deepEqual(timing.keys.slice(6),['warp_enabled','warp_cycle']);
 assert.equal(timing.cells[7].max,mode==='sequence'?9:5);
 if(mode==='sequence')assert.deepEqual(timing.cells[7].labels.slice(6),['LANE A','LANE B','LANE C','LANE D']);
 const pass=pages.find(p=>p.title==='WARP 1');assert(pass.global&&pass.category===3);assert.equal(pass.cells[5],null);assert.equal(pass.cells[4].value,1.71);assert.equal(pages.find(p=>p.title==='WARP 2').cells[3],null);
}
// Clock prediction is based on physical time and applies the ramp inverse.
let now=1000;const clock=new StepClock(()=>now);const lane={phase:0,stepMs:125,rateBeats:.25,cells:[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15]};
clock.ingest({epoch:'e',emittedAt:1000,sequenceClock:{at:1000,clip:0,launch:1,running:true,lanes:[lane,lane,lane,lane],warps:values,swing:.5}});
for(let ms=0;ms<700;ms+=7){now=1000+ms;const position=clock.positions(0,now)[0],expected=Math.floor(map.map(ms/500,true)/.25+1e-8);assert.equal(position,expected);}
const clips=new ClipClock(()=>now);now=1000;clips.ingest({epoch:'e',emittedAt:1000,sequenceClock:{at:1000,clip:0,launch:1,transport:true,positionMs:0,speed:1,subdivisionMs:125,swing:.6,warps:values}});
for(let ms=0;ms<700;ms+=17){now=1000+ms;near(clips.position(0,2345,now),swingClip(map.clip(ms,2345,500,true),2345,125,.6,true),.001);}
if(process.argv[2]){const doc=JSON.parse(fs.readFileSync(process.argv[2],'utf8')),ramp=doc.nativeRamp;delete doc.nativeRamp;validateComposition(doc);const w=doc.clips[0].warps,s={warp_enabled:+w.enabled,warp_cycle:[1,2,4,8,16,32].indexOf(w.cycle)};
 w.passes.forEach((p,i)=>{for(const[f,v]of Object.entries(p))s['warp'+(i+1)+'_'+(f==='divisions'?'div':f)]=f==='type'?['off','curve','euclidean'].indexOf(v):v;});const m=compileWarp(warpValues(s));ramp.forEach((v,i)=>near(m.ramp[i],v,1e-6));
 for(const bad of[3,0,1.5]){const invalid=structuredClone(doc);invalid.clips[0].warps.cycle=bad;assert.throws(()=>validateComposition(invalid));}
}
console.log('Timing Warps browser: native table fidelity, inverse mapping, all-mode contextual menus, active Step/Clip clock prediction, strict portable roundtrip PASS');

// Off exposes a straight table as well as bypassing all phase/time methods.
for(const settings of [{warp_enabled:0,warp1_type:1},{warp_enabled:1},{warp_enabled:1,warp1_type:1,warp1_mix:0}]){
 const m=compileWarp(warpValues(settings));assert.equal(m.active,false);for(let i=0;i<=512;i++)near(m.ramp[i],i/512,1e-7);near(m.map(1.23),1.23);
}
console.log('Warp disabled table and global/pass/Mix bypass: PASS');

const laneValues=warpValues({...settings,warp_cycle:6});
const shared=compileWarp(laneValues,3.25);
const sharedClock=new StepClock(()=>now);
const sharedLanes=[lane,{...lane,phase:2,stepMs:250,rateBeats:.5},lane,lane];
now=1000;
sharedClock.ingest({epoch:'ref',emittedAt:now,sequenceClock:{at:now,clip:0,launch:2,running:true,
 lanes:sharedLanes,warps:laneValues,swing:.66,warpTime:0,warpCycleBeats:3.25,warpStepBeats:.25}});
for(let ms=0;ms<730;ms+=9){
 now=1000+ms;
 const beat=warpCycleSwing(shared.map(ms/500,true),3.25,.25,.66,true);
 assert.equal(sharedClock.positions(0)[0],Math.floor(beat/.25+1e-8)<16?Math.floor(beat/.25+1e-8):-1);
 assert.equal(sharedClock.positions(0)[1],Math.floor(beat/.5+1e-8));
}
near(warpCycleSwing(shared.map(3.25,true),3.25,.25,.66,true),3.25);
const c=newComposition(),pass={type:'off',from:0,to:1,divisions:2,shape:1.36,grid:8,pulses:5,mix:1};
c.clips[0].warps={enabled:true,cycle:'lane-a',passes:Array.from({length:4},()=>({...pass}))};
for(const cycle of WARP_CYCLES){c.clips[0].warps.cycle=cycle;validateComposition(c);}
c.clips[0].warps.cycle='lane-e';assert.throws(()=>validateComposition(c),/unsupported cycle/);
console.log('Shared reference Warp browser: context, 13-step swing boundary, shared predictive clock and portable values PASS');
