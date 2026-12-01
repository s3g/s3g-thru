// The same map priority and one-based explicit address used by Sequence on Move.
export function activeSliceMap(frame,part=frame?.focus??0,step=-1,child=0){
 const clip=frame?.document?.clips[0],trig=clip?.sequence?.tracks[part]?.trigs.find(t=>t.step===step),parent=trig?.locks?.sound||{},own=child?trig?.burst?.[child-1]?.locks?.sound||{}:parent;
 const program={...clip?.parts[part]?.parameters,...parent,...own};
 if(clip?.parts[part]?.engine!=='slices')return null;
 const lane=clip.mode==='sequence'?part:frame.patches?.[part]??frame.patch??part;
 const maps=frame.sampleMarkers?.[lane]||{},mode=Math.round(program.slice_region_mode??1);
 const sources=mode===3||mode===4?['edited','file','transients']:mode===2?['file']:mode===1?['transients']:[];
 for(const key of sources){const rows=maps[key];if(Array.isArray(rows)&&rows.length&&rows.every(p=>Number.isFinite(p.position)))return {rows,count:rows.length,kind:key,end:maps[key+'End']??1,program};}
 if(mode===2&&clip.mode==='sequence')return {rows:[],count:0,kind:'missing-file',program};
 const count=Math.max(1,Math.min(128,Math.round(program.slice_regions??16))),width=mode===0?Math.max(.000001,Math.min(1,program.field??1)):1,low=mode===0?Math.max(0,Math.min(1-width,(program.locus??.5)-width/2)):0;
 return {rows:Array.from({length:count},(_,i)=>({position:low+i/count*width,label:''})),count,kind:'equal',end:low+width,program};
}
export function sequenceSliceMap(frame,part=frame?.focus??0,step=-1,child=0){
 return frame?.document?.clips[0]?.mode==='sequence'?activeSliceMap(frame,part,step,child):null;
}
export function sequenceSliceSelection(frame,part,step,child=0,numberOverride){
 const map=sequenceSliceMap(frame,part,step,child);if(!map)return null;
 const lane=frame.document.clips[0].sequence.tracks[part],trig=lane.trigs.find(t=>t.step===step)||{},parent=trig.locks||{},own=child?trig.burst?.[child-1]?.locks||{}:parent;
 const explicit=own.sound?.seq_slice??(child?parent.sound?.seq_slice:undefined);
 const position=own.position??parent.position??lane.defaults.position??map.program.locus??.5;
 const number=numberOverride??explicit??(map.count?(Math.max(0,Math.floor(position*(map.program.slice_regions??16)))%map.count)+1:1),index=number-1,valid=Number.isInteger(index)&&index>=0&&index<map.count;
 return {...map,mapEnd:map.end??1,number,valid,own:own.sound?.seq_slice!==undefined,inherited:child>0&&own.sound?.seq_slice===undefined&&parent.sound?.seq_slice!==undefined,explicit:explicit!==undefined,start:valid?map.rows[index].position:position,end:valid?(map.rows[index+1]?.position??map.end??1):position,label:valid?map.rows[index].label||'':''};
}

// Display actual emitted hits while editing lane defaults. This never writes a
// lock or substitutes a hypothetical continuously moving LFO for a sounding hit.
export function sequencePlayingSlice(frame,readout){
 if(!frame||readout?.clip!==frame.activeClip||readout.part!==frame.focus||!readout.hit||!/^[1-9][0-9]*$/.test(readout.hit.serial))return null;
 const v=readout.hit.values;if(!Array.isArray(v)||v.length!==10||!v.every(Number.isFinite))return null;
 const [step,child,number,count,position,start,end,note,velocity,duration]=v;
 if(!Number.isInteger(step)||step<0||step>=32||!Number.isInteger(child)||child<1||child>8||!Number.isInteger(number)||number<1||number>count||count>128||start<0||end>1||end<=start)return null;
 const map=sequenceSliceMap(frame,frame.focus,step,child);if(!map)return null;
 return {step,child,number,count,position,start,end,note,velocity,duration,label:map.count===count?map.rows[number-1]?.label||'':''};
}
