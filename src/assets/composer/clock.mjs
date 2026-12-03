import {compileWarp} from './warps.mjs';
function updateWarp(clock,state){
 const {warps,warpCycleBeats,warpStepBeats}=state,key=[warpCycleBeats,warpStepBeats,...(warps||[])].join(',');
 if(key!==clock.warpKey){clock.warp=compileWarp(warps?.length===34?warps:undefined,warpCycleBeats);clock.warpKey=key;clock.phases=[];}
}
export function swingPhase(phase,amount=.5,inverse=false){
 const s=Math.max(.5,Math.min(.75,amount));if(s===.5)return phase;
 const pair=2*Math.floor(phase/2),x=phase-pair;
 return pair+(inverse?(x<2*s?x/(2*s):1+(x-2*s)/(2*(1-s))):(x<1?x*2*s:2*s+(x-1)*2*(1-s)));
}
export function swingClip(time,span,subdivision,amount=.5,inverse=false){
 if(amount===.5||!(span>0)||!(subdivision>0))return time;
 time=Math.max(0,Math.min(span,time));const tail=2*subdivision*Math.floor(span/(2*subdivision));
 if(time>=tail&&span>tail){const length=(span-tail)/subdivision,mapped=swingPhase(length,amount),x=(time-tail)/subdivision;
  return tail+(inverse?swingPhase(x*mapped/length,amount,true):swingPhase(x,amount)*length/mapped)*subdivision;}
 return swingPhase(time/subdivision,amount,inverse)*subdivision;
}
export function warpCycleSwing(beat,period,subdivision,amount=.5,inverse=false){
 const start=Math.floor(beat/period)*period;
 return start+swingClip(beat-start,period,subdivision,amount,inverse);
}
// A device-authored route avoids guessing random, vertical or rotated traversal.
export class StepClock {
 constructor(now=()=>performance.now()){this.now=now;this.offset=Infinity;this.anchor=null;this.phases=[];this.emission=-Infinity;this.epoch=null;}
 ingest(status){const c=status.sequenceClock;if(!c||!Array.isArray(c.lanes)||c.lanes.length!==4||!Number.isFinite(c.at)||!Number.isFinite(status.emittedAt))return false;
  if(this.epoch===status.epoch&&status.emittedAt<this.emission)return false;this.epoch=status.epoch;this.emission=status.emittedAt;
  updateWarp(this,c);const received=this.now(),offset=received-status.emittedAt;this.offset=Math.min(this.offset,offset);
  const identity=`${status.epoch}:${c.clip}:${c.launch}`;
  if(this.anchor?.identity!==identity){this.phases=[];this.offset=offset;}
  this.anchor={...c,identity,localAt:c.at+this.offset,received};return true;
 }
 positions(clip,now=this.now()){const a=this.anchor;if(!a||a.clip!==clip||!a.running||now-a.received>750){this.phases=[];return [-1,-1,-1,-1];}
  const shared=a.warpStepBeats>0&&a.warpCycleBeats>0&&Number.isFinite(a.warpTime);
  const elapsed=Math.max(0,now-a.localAt);
  const sharedBeat=time=>warpCycleSwing(this.warp.map(time,true),a.warpCycleBeats,a.warpStepBeats,a.swing??.5,true);
  const startBeat=shared?sharedBeat(a.warpTime):0;
  const playedBeats=shared?sharedBeat(a.warpTime+elapsed*(a.lanes[0].rateBeats/a.lanes[0].stepMs))-startBeat:0;
  return a.lanes.map((lane,p)=>{if(!Number.isFinite(lane.phase)||!(lane.stepMs>0)||!Array.isArray(lane.cells))return -1;
   if(shared){
    const index=Math.floor(lane.phase+playedBeats/lane.rateBeats+1e-8)-Math.floor(lane.phase+1e-8);
    return index>=0&&index<lane.cells.length?lane.cells[index]:-1;
   }
   const desired=lane.phase+elapsed/lane.stepMs;
   const old=this.phases[p];let phase=desired;
   if(old&&old.stepMs===lane.stepMs&&old.swing===(a.swing??.5)&&now>=old.at){const predicted=old.phase+(now-old.at)/lane.stepMs;const correction=Math.max(-.08,Math.min(.08,desired-predicted));phase=Math.max(old.phase,predicted+correction);if(Math.abs(desired-predicted)>2)phase=desired;}
   phase=Math.max(phase,Math.floor(lane.phase));this.phases[p]={phase,at:now,stepMs:lane.stepMs,swing:a.swing??.5};const warpPhase=x=>this.warp.map(x*(lane.rateBeats||1),true)/(lane.rateBeats||1);const index=Math.floor(swingPhase(warpPhase(phase),a.swing??.5,true)+1e-8)-Math.floor(swingPhase(warpPhase(lane.phase),a.swing??.5,true)+1e-8);return index>=0&&index<lane.cells.length?lane.cells[index]:-1;
  });
 }
}

// Clip ruler animation shares the device-authored timestamp with Sequence.
export class ClipClock {
 constructor(now=()=>performance.now()){this.now=now;this.offset=Infinity;this.anchor=null;}
 ingest(status){const c=status.sequenceClock;if(!c||!Number.isFinite(c.positionMs)||!Number.isFinite(c.at)||!Number.isFinite(status.emittedAt))return;
 updateWarp(this,c);const received=this.now(),identity=status.epoch+':'+c.clip+':'+c.launch;if(this.anchor?.identity!==identity)this.offset=Infinity;
 if(this.anchor?.identity===identity&&c.at<this.anchor.at)return;this.offset=Math.min(this.offset,received-status.emittedAt);this.anchor={...c,identity,localAt:c.at+this.offset,received};
 }
 position(clip,span,now=this.now()){const a=this.anchor;if(!a||a.clip!==clip||!a.transport||now-a.received>750||now-a.localAt>750)return null;const physical=this.warp.clip(swingClip(a.positionMs,span,a.subdivisionMs,a.swing??.5),span,a.subdivisionMs*4)+Math.max(0,now-a.localAt)*a.speed;return swingClip(this.warp.clip(((physical%span)+span)%span,span,a.subdivisionMs*4,true),span,a.subdivisionMs,a.swing??.5,true);}
}
