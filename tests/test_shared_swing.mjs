import assert from 'node:assert/strict';
import {StepClock,ClipClock,swingPhase,swingClip} from '../src/assets/composer/clock.mjs';
for(const s of [.5,.6,.75]){
 for(let x=-10;x<100;x+=.03125)assert(Math.abs(swingPhase(swingPhase(x,s),s,true)-x)<1e-8);
 for(const span of [40,100,125,180,250,325,1000,2345])for(let i=0;i<=100;i++){
  const x=span*i/100;assert(Math.abs(swingClip(swingClip(x,span,125,s),span,125,s,true)-x)<1e-8);
 }
}
let now=0;const clock=new StepClock(()=>now),clip=new ClipClock(()=>now);
const status={epoch:'swing',emittedAt:0,sequenceClock:{at:0,clip:0,launch:1,running:true,transport:true,positionMs:0,speed:1,swing:.75,subdivisionMs:125,lanes:Array.from({length:4},()=>({phase:0,stepMs:125,cells:Array.from({length:16},(_,i)=>i)}))}};
clock.ingest(status);clip.ingest(status);
now=130;assert.equal(clock.positions(0)[0],0);assert(Math.abs(clip.position(0,2000)-130/1.5)<1e-8);
now=190;assert.equal(clock.positions(0)[0],1);assert(Math.abs(clip.position(0,2000)-130)<1e-8);
now=250;assert.equal(clock.positions(0)[0],2);assert.equal(clip.position(0,2000),250);
// Snapshots can arrive in the long part after the unswung numerical boundary.
const delayed=structuredClone(status);delayed.emittedAt=delayed.sequenceClock.at=150;delayed.sequenceClock.lanes.forEach(l=>l.phase=1.2);now=150;clock.ingest(delayed);assert.equal(clock.positions(0)[0],0);now=188;assert.equal(clock.positions(0)[0],1);
console.log('Browser swing: native-routed step cursors, grooved clip ruler, delayed snapshots, negative phase, inverse and incomplete final pairs: PASS');
