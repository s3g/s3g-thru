import assert from 'node:assert/strict';

export function testUiBackground({drawWrites,screenText,screenBits,paramReads,paramWrites,blockingWrites,params}){
 const state=globalThis.__testFx.state(),P=globalThis.__testParams,seq=globalThis.__testSequence.model,
       layers=globalThis.__testLayers.model,poll=globalThis.__testUiPolling,bg=globalThis.__testBackground,
       lfo=globalThis.__testLfo,custom=globalThis.__testCustomMidi.ui;
 const oldGet=globalThis.host_module_get_param,oldNow=Date.now;
 let now=900000,mode=0,playing=false,reads=[];
 const setup=(m=0)=>{
  globalThis.init();mode=m;
  Object.assign(state,{view:'settings',algorithm:4,splitEnabled:[1,2,3,4,6].includes(m),quadMode:m===3||m===6,
   sharedDual:m===2,bankMode:m===4,splitFocus:0,lane:1,activeClip:0,editorReady:true,clipPlaying:playing,
   clipRecording:false,recording:false,modeRequest:null,focusButtonHeld:false,performanceArmed:false,
   performanceVisible:false,shiftHeld:false,deleteHeld:false,actionMessageTicks:0,messageTicks:0,savedTicks:0,saveStatus:0});
  Object.assign(seq,{active:m===6,held:false,pad:-1,data:{active:m===6?1:0,edit:0,held:-1,step:0,child:0,
   steps:Array.from({length:32},()=>[1,.5]),length:16,lanes:Array.from({length:4},()=>[0,16,4,1,0]),values:[]}});
  layers.active=m===5;layers.focus=0;lfo.model.live={owner:0,v:[]};
  P.algorithm.value=4;P.split_mode.value=m;P.voice_engine_mode.value=0;P.live_source.value=0;
  state.settingsPage=globalThis.__testSplit.pages().findIndex(p=>p.title==='ENGINE');
  Object.assign(poll,{supported:true,lastFrame:-Infinity,editorPending:false});poll.cache.clear();
  globalThis.__testWarp.cache.visible=false;lfo.model.visible=false;
 };
 const frame=()=>{now+=20;globalThis.tick();};
 const texts=()=>[...screenText.values()].map(x=>String(x[2]));
 try{
  Date.now=()=>now;
  globalThis.host_module_get_param=key=>{
   reads.push(key);if(key.startsWith('ui_poll_'))return JSON.stringify({v:1,values:{clip_bank_state:'0,-1,'+Number(playing)+',0',...(key==='ui_poll_slice'?{slice_editor_state:JSON.stringify({v:1,active:1,count:1,points:[0,1],duration:1000,lane:1,part:0,cursor:0,selected:0,boundary:0,page:0,mode:0,source:0,preroll:0})}:{})}});
   return '';
  };
  const cadence=[];
  for(mode=0;mode<7;mode++)for(playing of [false,true]){
   setup(mode);frame();reads=[];const ticks=state.ticks;
   for(let i=0;i<500;i++){now+=2;globalThis.tick();}
   assert(state.ticks-ticks>=62&&state.ticks-ticks<=63,'Every mode bounds background frames regardless of Play');
   assert(reads.length<=128,'Every mode uses bounded snapshot traffic: '+mode+' '+reads.join(','));
   assert(reads.every(k=>k.startsWith('ui_poll_')),'No scalar sweeps in stopped/free-play modes');
   cadence.push([mode,playing,state.ticks-ticks,reads.length]);
  }
  playing=false;setup(0);frame();
  const ticks=state.ticks,writes=paramWrites.length;P.locus.value=.5;
  globalThis.onMidiMessageInternal([0x90,68,100]);assert(state.activePads.has(68),'Pad feedback is immediate between display ticks');
  globalThis.onMidiMessageInternal([0x80,68,0]);assert(!state.activePads.has(68));
  const pos=P.locus.value;globalThis.__testResetEncoders();globalThis.onMidiMessageInternal([0xb0,72,8]);
  assert(P.locus.value!==pos&&paramWrites.slice(writes).some(([k])=>k==='locus'),'Physical encoders write immediately between display ticks');
  globalThis.tick();assert.equal(state.ticks,ticks,'Input handling does not require the next background frame');
  // Dedicated tools occupy one slow query slot and retain regular status jobs.
  for(const [view,wanted,m]of [['projects','projects',0],['sliceEdit','slice',0],['midiMapPicker','custom',0],['bankRecovery','bank',4]]){
   setup(m);state.view=view;frame();reads=[];for(let i=0;i<30;i++)frame();
   assert(reads.includes('ui_poll_'+wanted),view+' refreshes its own detail');assert(reads.includes('ui_poll_status'));
   assert(reads.filter(k=>k.startsWith('ui_poll_')).length<=60,'Tools retain the two-snapshot budget');
  }
  // Background project completion cannot query through a just-invalidated cache
  // or present empty defaults as a successfully loaded project.
  setup(0);state.view='projects';state.activeClip=0;
  const project=globalThis.__testProjects.model;project.serial=10;project.pending=null;
  poll.cache.set('project_state',JSON.stringify({v:1,job:0,serial:11,ok:1}));poll.cache.set('project_files','["Restored"]');
  const beforeReads=reads.length;globalThis.__testSliceUi.cached(bg.readProject);
  assert.equal(project.serial,11);assert.equal(state.editorReady,false);assert(poll.editorPending);
  assert.equal(reads.length,beforeReads,'Project recovery defers its uncached editor query');

  setup(0);state.view='settings';poll.supported=true;
  // Repaint comparisons inspect actual output; values and lock/automation
  // markers are part of the same command stream as the labels and graphs.
  let pages=globalThis.__testSplit.pages();state.settingsPage=pages.findIndex(p=>p.title==='EFFECTS');
  globalThis.__testClearDisplay();globalThis.__testFx.draw();
  let at=drawWrites.length;for(let i=0;i<100;i++)globalThis.__testFx.draw();
  assert.equal(drawWrites.length,at,'Unchanged Effects produces no screen commands');
  P.effect_drive.value=.73;at=drawWrites.length;globalThis.__testFx.draw();const changed=drawWrites.slice(at);
  assert(changed.length>0,'A live parameter edit redraws');
  globalThis.__testClearDisplay();at=drawWrites.length;globalThis.__testFx.draw();
  assert.deepEqual(drawWrites.slice(at),changed,'Cached changed frame exactly matches forced full rendering');
  // The ordinary LFO destination controls stay visible as automation moves.
  const owner=state.splitEnabled?state.splitFocus:0;
  lfo.model.live={owner,v:[[owner,'effect_drive',.25,.73]]};at=drawWrites.length;globalThis.__testFx.draw();assert(drawWrites.length>at);
  at=drawWrites.length;globalThis.__testFx.draw();assert.equal(drawWrites.length,at);
  lfo.model.live.v[0][2]=.5;globalThis.__testFx.draw();assert(drawWrites.length>at,'LFO movement must repaint without a dial event');
  lfo.model.live={owner,v:[]};
  for(const title of ['ENGINE','TAPE','REVERB','STEREO / ROTARY','PADS & SCALE']){
   state.settingsPage=pages.findIndex(p=>p.title===title);globalThis.__testFx.draw();at=drawWrites.length;
   for(let i=0;i<30;i++)globalThis.__testFx.draw();assert.equal(drawWrites.length,at,title+' suppresses identical frames');
  }
  state.view='pages';state.pageTier='all';state.pageSelection=0;globalThis.__testTools.drawAll();at=drawWrites.length;
  for(let i=0;i<30;i++)globalThis.__testTools.drawAll();assert.equal(drawWrites.length,at,'Navigation does not repaint until it changes');
  state.pageSelection=1;globalThis.__testTools.drawAll();assert(drawWrites.length>at);
  // Save notifications form part of the cached menu frame and clear correctly.
  state.view='settings';state.settingsPage=pages.findIndex(p=>p.title==='EFFECTS');state.saveStatus=2;
  globalThis.__testTools.drawAll();globalThis.__testTools.drawAll();at=drawWrites.length;
  for(let i=0;i<30;i++)globalThis.__testTools.drawAll();assert.equal(drawWrites.length,at,'Unchanged Saving glyph does not repaint every tick');
  state.saveStatus=3;state.savedTicks=10;globalThis.__testTools.drawAll();assert(drawWrites.length>at);at=drawWrites.length;
  state.savedTicks=0;globalThis.__testTools.drawAll();assert(drawWrites.length>at,'Saved overlay disappears without leaving stale pixels');

  lfo.model.data={selected:0,primary:4,motionSound:0,values:Array.from({length:8},()=>[0,0,0,1,0,0,0,10,0,0,-1,0]),
   parts:[0,4],engines:[-1,4],allowed:[0,...lfo.catalog.filter(d=>d.scope!=='engine'||d.engines.includes(4)).map(d=>d.id)],trig:[]};
  const groups=lfo.groups(),builds=bg.lfoCache.builds;
  for(let i=0;i<100;i++)assert.strictEqual(lfo.groups(),groups);
  assert.equal(bg.lfoCache.builds,builds,'Unchanged LFO group list builds once');
  lfo.model.picker={slot:0,stage:'params',group:Math.min(1,groups.length-1),selection:0};
  const rows=lfo.rows();for(let i=0;i<100;i++)assert.strictEqual(lfo.rows(),rows,'Parameter rows retain their identity');
  lfo.model.data.allowed=[0];assert.notStrictEqual(lfo.groups(),groups,'Availability changes rebuild the picker');
  state.splitEnabled=true;const dual=lfo.groups();state.splitEnabled=false;assert.notStrictEqual(lfo.groups(),dual,'Scope changes rebuild the picker');
  custom.pickerTier=0;const root=bg.customRows();for(let i=0;i<100;i++)assert.strictEqual(bg.customRows(),root);
  custom.pickerTier=1;custom.pickerGroup=globalThis.__testCustomMidi.groups()[0];const midiRows=bg.customRows(),midiParams=bg.customParams(custom.pickerGroup);
  for(let i=0;i<100;i++){assert.strictEqual(bg.customRows(),midiRows);assert.strictEqual(bg.customParams(custom.pickerGroup),midiParams);}
  assert.deepEqual(midiRows,midiParams.map(p=>p.name),'Indexed picker preserves registry ordering and full names');
  console.log('UI background repair: 14 mode/transport cases at 500-Hz host cadence, <=2 snapshot jobs/frame, immediate pad/encoder input, tool detail slots, project handoff, identical-frame suppression, exact changed rendering, live LFO/overlays and context-aware picker reuse PASS');
 }finally{Date.now=oldNow;globalThis.host_module_get_param=oldGet;}
}
