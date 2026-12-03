import {clone,validateComposition,parseCompositionJSON,selectComposition} from './format.mjs';
import {ClipClock} from './clock.mjs';
import {isMaterialEvent,materialCellIndex,materialPadLabel,materialPadLayout,materialNotePayload} from './material-view.mjs';
import {openPack,buildPack,sha256} from './pack.mjs';
import {curveLabel,curveBounds,curveMeta,snapTime,notePayload,pointPayload,displayTime,readTime,validPerformance,noteName,TYPES,bindingTarget,routeKey,activeCurve,curveValue,storageValue,menuValue,PIANO_ROW,PIANO_HEIGHT,pitchY,pitchAt,pianoLayout,notePolyphony,MAX_PIANO_NOTES} from './workspace-model.mjs';
const NS='http://www.w3.org/2000/svg',svg=(tag,attrs={})=>{const e=document.createElementNS(NS,tag);for(const[k,v]of Object.entries(attrs))e.setAttribute(k,v);return e;};
const el=(tag,text)=>{const e=document.createElement(tag);if(text!==undefined)e.textContent=text;return e;};
export class ClipWorkspace {
 constructor(root,api){this.root=root;this.api=api;this.version='';this.performance=null;this.loading=false;this.selectedNote=0;this.selectedPoint=0;this.selectedPoints=new Set;this.curve=0;this.exportSlots=new Set;this.arms=new Set;this.armControls=new WeakMap;this.activeTouches=new Map;this.allArmed=true;this.drag=null;this.busy=false;this.collection=null;this.selectedFiles=new Set;this.cursorMs=0;this.cursorWriting=false;this.bindings=new Map;this.selectedControl=null;this.virtualCurve=null;this.clipClock=new ClipClock;this.gesture=0;this.rollCentered=false;
 root.innerHTML=`<header class="workspace-heading"><h2>CLIPS</h2><span id="clip-state"></span><button type="button" id="clip-expand" aria-expanded="true">Hide editor</button></header>
 <div id="clip-strip" role="list" aria-label="Move project clips"></div>
 <div class="clip-tools"><label>NAME <input id="clip-name" maxlength="40" aria-label="Clip name"></label><button id="clip-rename">Rename</button><button id="clip-copy">Copy</button><label>DEST <select id="clip-dest" aria-label="Destination clip"></select></label><button id="clip-paste">Paste</button><button id="clip-duplicate">Duplicate</button><button id="clip-undo">Undo edit</button><button id="clip-redo" disabled>Redo edit</button><button id="clip-undo-take">Undo take</button><label>CLEAR <select id="clip-clear-kind"><option value="5">Recorded notes</option><option value="6">Parameter recordings</option><option value="7">Notes + parameters</option><option value="8">Authored Sequence</option></select></label><button id="clip-clear">Clear…</button></div>
 <div id="clip-editor-body"><div class="record-tools"><button id="clip-record" aria-pressed="false">Record</button><label>MODE <select id="clip-record-mode" aria-label="Clip record mode" data-unavailable="true"><option value="0">Replace</option><option value="1">Overdub</option></select></label><label>CAPTURE <select id="clip-record-target"><option value="3">Notes + parameters</option><option value="1">Notes</option><option value="2">Parameters</option></select></label><label><input type="checkbox" id="clip-arm-all" checked> All parameters</label><span id="clip-arm-count">Touch capture</span><button id="clip-arm-clear">Clear arms</button></div>
 <div class="timeline-tools"><label>TIME <select id="clip-unit"><option value="beats">Beats</option><option value="ms">Milliseconds</option></select></label><label>SNAP <input id="clip-snap" type="number" min="0" value="0" step="0.0625"></label><label>ZOOM <select id="clip-zoom"><option value="1">1×</option><option value="2">2×</option><option value="4">4×</option><option value="8">8×</option></select></label><label>CLIP LENGTH <input id="clip-length" type="number" min="0.001" value="4"></label><label><input type="checkbox" id="clip-beat-sync" checked> Follow tempo</label><button id="clip-length-set">Resize clip</button><output id="clip-position">Stopped</output></div>
 <div class="cursor-tools"><label>CURSOR <input id="clip-cursor" type="number" min="0" value="0"></label><label><input id="cursor-write" type="checkbox"> Points at cursor</label><label>NOTES <select id="roll-view"><option value="edit">Edit part</option><option value="all">All parts</option></select></label><button id="roll-center">Center notes</button><span id="cursor-control">Select a menu control to view its curve.</span></div>
 <p class="workspace-hint">Click the ruler or empty roll to place the edit cursor; menu adjustments then write points there. Double-click a pitch row to add a note. Drag notes to move; drag their right edge for duration. Shift + drag selects a time range.</p>
 <div class="roll-ruler"><span class="piano-gutter" id="roll-scale" title="Current part root and scale">PITCH</span><div id="clip-ruler-scroll"><svg id="clip-ruler" tabindex="0" role="slider" aria-label="Automation edit cursor" aria-valuemin="0"></svg></div></div>
 <div class="piano-roll"><div id="piano-key-scroll"><svg id="piano-keys" aria-hidden="true"></svg></div><div class="timeline-scroll" id="clip-note-scroll"><svg id="clip-notes" tabindex="0" role="img" aria-label="Piano roll of recorded notes"></svg></div></div>
 <div class="event-tools"><strong id="clip-event-label">Select a note</strong><label>START <input id="event-start" type="number" min="0"></label><label>DUR <input id="event-duration" type="number" min="0.001"></label><label>NOTE <select id="event-note" aria-label="Note in current root and scale"></select></label><label hidden>LANE <select id="event-lane" aria-label="Material source lane"><option value="1">1</option><option value="2">2</option><option value="3">3</option><option value="4">4</option></select></label><label hidden>PAD <select id="event-pad" aria-label="Material pad"></select></label><label>VEL <input id="event-velocity" type="number" min="1" max="127" step="1"></label><label>ENTRY <select id="event-entry"><option value="255">Lane engine</option><option value="0">E1</option><option value="1">E2</option><option value="2">E3</option><option value="3">E4</option><option value="4">E5</option><option value="5">E6</option><option value="6">E7</option><option value="7">E8</option></select></label><button id="event-update">Update note</button><button id="event-delete">Delete note</button></div>
 <div class="curve-tools"><label>AUTOMATION <select id="clip-curve" aria-label="Recorded parameter curve"></select></label><button id="curve-show-control">Find control</button><span id="point-count">0 selected</span><button id="points-all">All points</button><button id="points-duplicate">Duplicate</button><label>TIME <input id="point-time" type="number" min="0"></label><label>VALUE <input id="point-value" type="number"></label><output id="point-value-label"></output><button id="point-update">Update point</button><button id="point-delete">Delete point</button></div>
 <div class="automation-roll"><span class="piano-gutter">CURVE</span><div class="timeline-scroll" id="clip-curve-scroll"><svg id="clip-automation" tabindex="0" role="img" aria-label="Parameter recording curve"></svg></div></div>
 <div class="phrase-tools"><strong>RANGE</strong><label>FROM <input id="phrase-start" type="number" min="0" value="0"></label><label>TO <input id="phrase-end" type="number" min="0" value="4"></label><button id="phrase-all">Whole clip</button><label><input id="phrase-notes" type="checkbox" checked> Notes</label><label><input id="phrase-curves" type="checkbox" checked> Parameter motion</label><label><input id="phrase-parts" type="checkbox" checked> All parts</label><select id="phrase-operation" aria-label="Range operation"><option value="0">Repeat after</option><option value="1">Shift time</option><option value="2">Stretch time</option><option value="3">Transpose notes</option><option value="4">Reverse time</option><option value="5">Copy at offset</option><option value="6">Quantize</option></select><label>AMOUNT <input id="phrase-amount" type="number" value="1" step="0.0625"></label><label>COPIES <input id="phrase-copies" type="number" min="1" max="16" value="1"></label><button id="phrase-apply">Apply range</button></div>
 <details class="browser-keyboard"><summary>Play / record notes from the browser</summary><div class="keyboard-tools"><label>OCTAVE <input id="key-octave" type="number" min="0" max="8" value="4"></label><span>Targets the current EDIT part</span></div><div id="browser-keys"></div></details>
 </div>
 <details id="collection-tools"><summary>.thrupack collections · import / export</summary><div class="collection-actions"><label><input id="pack-audio" type="checkbox" checked data-offline="true"> Include WAVs</label><label><input id="pack-chains" type="checkbox" data-offline="true"> Include chains</label><button id="pack-export">Export checked clips</button><label class="file-button">Open collection <input id="pack-file" type="file" accept=".thrupack,.json" data-offline="true"></label><label class="file-button">Link WAVs <input id="pack-wavs" type="file" accept=".wav" multiple data-offline="true"></label><button id="pack-save" data-offline="true">Save collection</button><button id="pack-import">Import selected…</button><button id="pack-import-undo">Undo import</button></div><p id="pack-status">Check clips above to export. Opening a file does not change Move.</p><div id="pack-clips"></div><div id="pack-assets"></div></details>
 <dialog id="workspace-confirm"><form method="dialog"><p id="workspace-confirm-text"></p><div><button value="cancel" data-offline="true">Cancel</button><button value="confirm" id="workspace-confirm-yes" data-offline="true">Confirm</button></div></form></dialog>`;
 this.$=id=>root.querySelector('#'+id);this.setupCompositionLayout();this.mount();this.keyTimer=setInterval(()=>{if(this.api.linked()&&(this.root.querySelector('#browser-keys .held')||this.api.materialHeld?.()))this.send('keysalive',[this.frame().focus,0],'keys-alive');if(this.api.linked())for(const[route,target]of this.activeTouches)this.send('touch',[target.part,target.id,1],'touch-pulse:'+route);},500);window.addEventListener('pagehide',()=>clearInterval(this.keyTimer));
 }
 setupCompositionLayout(){
  const root=this.root,$=this.$;this.editorView='piano';this.drawer=null;$('clip-expand').textContent='Hide clips';root.querySelector('.workspace-heading h2').textContent='COMPOSE';
  const tabs=el('div');tabs.id='editor-tabs';tabs.setAttribute('role','tablist');tabs.setAttribute('aria-label','Clip editor');
  for(const[id,label]of [['piano','Notes / motion'],['sequence','Sequence']]){const button=el('button',label);button.id='editor-'+id;button.type='button';button.dataset.offline='true';button.setAttribute('role','tab');button.setAttribute('aria-selected',String(id==='piano'));button.onclick=()=>this.setEditorView(id,true);tabs.append(button);}
  const record=$('clip-record'),recordMode=$('clip-record-mode').closest('label'),capture=$('clip-record-target').closest('label');
  tabs.append(record,recordMode,capture);root.insertBefore(tabs,$('clip-editor-body'));
  const steps=el('div');steps.id='clip-sequence-body';steps.hidden=true;const nativeSteps=document.getElementById('sequence-editor');if(nativeSteps)steps.append(nativeSteps);root.append(steps);
  const tools=el('div');tools.id='editor-tools';tools.setAttribute('aria-label','Clip tools');const drawers=el('div');drawers.id='editor-drawers';
  const undo=$('clip-undo'),redo=$('clip-redo');const drawerSpecs=[['clip','Clip tools',root.querySelector('.clip-tools')],['note','Note',root.querySelector('.event-tools')],['point','Point',null],['recording','Recording',root.querySelector('.record-tools')],['phrase','Range tools',root.querySelector('.phrase-tools')],['keys','Keyboard',root.querySelector('.browser-keyboard')],['files','Collections',$('collection-tools')]];
  for(const[id,label,content]of drawerSpecs){const panel=el('section');panel.id='drawer-'+id;panel.className='editor-drawer';panel.hidden=true;panel.setAttribute('aria-label',label);const heading=el('header'),title=el('h3',label),close=el('button','Close');close.type='button';close.dataset.offline='true';close.onclick=()=>this.closeDrawer();heading.append(title,close);panel.append(heading);
   if(id==='point'){const fields=el('div');fields.id='point-single';fields.className='point-tools';for(const control of[$('point-time').closest('label'),$('point-value').closest('label'),$('point-value-label'),$('point-update'),$('point-delete')])fields.append(control);panel.append(fields);const group=el('div');group.id='point-group';group.className='point-tools';group.innerHTML='<p>Selected points · current curve only</p><label>TIME Δ <input id="points-time" type="number" value="0" step=".01"></label><label>VALUE Δ <input id="points-value" type="number" value="0" step=".01"></label><label>STRETCH <input id="points-stretch" type="number" value="1" min=".0625" max="16" step=".01"></label><button id="points-apply">Apply to selected</button><button id="points-delete">Delete selected</button>';panel.append(group);}else if(content){if(content.tagName==='DETAILS')content.open=true;panel.append(content);}
   drawers.append(panel);const button=el('button',label);button.type='button';button.id='tool-'+id;button.dataset.offline='true';button.setAttribute('aria-controls',panel.id);button.setAttribute('aria-expanded','false');button.onclick=()=>this.toggleDrawer(id);tools.append(button);
  }
  undo.classList.add('editor-undo');tools.append(undo,redo);root.append(tools,drawers);$('clip-automation').setAttribute('preserveAspectRatio','none');root.querySelector('.workspace-hint').title=root.querySelector('.workspace-hint').textContent;
  document.addEventListener('pointerdown',e=>{if(this.drawer&&!drawers.contains(e.target)&&!tools.contains(e.target))this.closeDrawer(false);});root.addEventListener('keydown',e=>{if(e.key==='Escape'&&this.drawer){this.closeDrawer();e.stopPropagation();}});
  const resize=new ResizeObserver(()=>{if(this.layoutFrame)return;this.layoutFrame=requestAnimationFrame(()=>{this.layoutFrame=null;if($('clip-note-scroll').clientWidth>0)this.drawTimeline();});});resize.observe($('clip-note-scroll'));this.layoutResize=resize;window.addEventListener('pagehide',()=>{resize.disconnect();if(this.layoutFrame)cancelAnimationFrame(this.layoutFrame);this.layoutFrame=null;});
  window.addEventListener('pageshow',event=>{if(event.persisted)resize.observe($('clip-note-scroll'));});
 }
 toggleDrawer(id){if(this.drawer===id)return this.closeDrawer();this.closeDrawer(false);this.drawer=id;this.$('drawer-'+id).hidden=false;this.$('tool-'+id).setAttribute('aria-expanded','true');}
 closeDrawer(focus=true){const id=this.drawer;if(!id)return;if(id==='keys')this.releaseKeys();this.$('drawer-'+id).hidden=true;this.$('tool-'+id).setAttribute('aria-expanded','false');this.drawer=null;if(focus)this.$('tool-'+id).focus();}
 setEditorView(view,user=false){if(view==='sequence'&&!this.clip()?.sequence)return;this.editorView=view;if(view==='piano'&&user)this.api.laneDefaults?.();if(view==='sequence')this.setCursorWriting(false);this.$('clip-editor-body').hidden=view!=='piano';this.$('clip-sequence-body').hidden=view!=='sequence';const steps=document.getElementById('sequence-editor');if(steps)steps.hidden=view!=='sequence'||!this.clip()?.sequence;for(const id of['piano','sequence'])this.$('editor-'+id).setAttribute('aria-selected',String(view===id));this.api.editorView?.(view);if(view==='piano'){this.drawTimeline();if(!this.rollCentered)this.centerRoll();}}
 resetProject(){this.version='';this.performance=null;this.selectedNote=this.selectedPoint=0;this.selectedPoints.clear();this.exportSlots.clear();this.drag=null;this.cursorMs=0;this.cursorWriting=false;this.selectedControl=this.virtualCurve=null;this.bindings.clear();this.bindingSignature=this.clipSignature=this.scaleSignature=null;this.focus=-1;this.activeTouches.clear();this.clipClock.anchor=null;this.phraseClip=-1;this.rollCentered=false;for(const key of this.root.querySelectorAll('#browser-keys .held'))key.classList.remove('held');}
 frame(){return this.api.frame();}clip(){return this.frame()?.document.clips[0];}tempo(){return this.performance?.loop.recorded!==false&&this.performance?.loop.recordedTempo||this.frame()?.document.tempo||120;}unit(){return this.$('clip-unit').value;}
 span(){const loop=this.performance?.loop;return Math.max(50,loop&&loop.recorded!==false&&loop.durationMs>1?loop.durationMs:Math.min(120000,240000/this.tempo()));}toDisplay(ms){return displayTime(ms,this.unit(),this.tempo());}fromDisplay(n){return readTime(n,this.unit(),this.tempo());}
 snap(ms){return snapTime(ms,{unit:this.unit(),snap:this.$('clip-snap').valueAsNumber,tempo:this.tempo()});}
 send(kind,values,key=kind){if(!this.api.linked())return;this.api.push(kind,values,(['key','materialpad','touch','record','cliptool','keyboardoff'].includes(kind)||kind==='materialnote'&&!values[1])?key+':'+(this.edge=(this.edge||0)+1):key);}
 async confirm(text){const dialog=this.$('workspace-confirm');this.$('workspace-confirm-text').textContent=text;return await new Promise(resolve=>{dialog.onclose=()=>resolve(dialog.returnValue==='confirm');dialog.showModal();});}
 tool(op,dest=this.frame().activeClip){this.send('cliptool',[this.frame().focus,op,dest],'clip-tool');this.version='';}
 mount(){const $=this.$;
 $('clip-expand').onclick=()=>{const hidden=$('clip-strip').hidden=!$('clip-strip').hidden;$('clip-expand').textContent=hidden?'Show clips':'Hide clips';$('clip-expand').setAttribute('aria-expanded',String(!hidden));};
 const rename=()=>{const name=$('clip-name').value;if(!/^[A-Za-z0-9 _-]{0,40}$/.test(name)){this.api.message('Use up to 40 letters, numbers, spaces, - or _.',true);return;}const hex=Array.from(new TextEncoder().encode(name),b=>b.toString(16).padStart(2,'0')).join('')||'-';this.send('name',[this.frame().focus,hex],'clip-name');};
 $('clip-rename').onclick=rename;$('clip-name').onkeydown=e=>{if(e.key==='Escape')$('clip-name').value=this.clip()?.name||'';};
 $('clip-copy').onclick=()=>this.tool(0);$('clip-paste').onclick=async()=>{const dest=Number($('clip-dest').value);if(this.frame().occupied[dest]&&!await this.confirm('Replace clip '+(dest+1)+' with the copied clip?'))return;this.tool(1,dest);};$('clip-duplicate').onclick=()=>this.tool(2,Number($('clip-dest').value));$('clip-undo').onclick=()=>this.tool(3);$('clip-redo').onclick=()=>this.tool(9);$('clip-undo-take').onclick=()=>this.tool(4);
 $('clip-clear').onclick=async()=>{const selection=$('clip-clear-kind');if(await this.confirm('Clear '+selection.selectedOptions[0].text.toLowerCase()+' in this clip? Samples and other clip content remain.'))this.tool(Number(selection.value));};
 $('clip-record-mode').onchange=()=>this.send('recordmode',[this.frame().focus,Number($('clip-record-mode').value)]);
 $('clip-record').onclick=async()=>{
  const frame=this.frame(),wasRecording=this.recording;
  if(!frame||!this.api.linked()||!this.recordModeReady)return;
  const mode=Number($('clip-record-mode').value);
  if(!wasRecording&&mode===0&&this.recordedContent){
    if(!await this.confirm('Replace the recorded notes and gestures in this clip? Samples and settings stay loaded.'))return;
    const current=this.frame();
    if(!this.api.linked()||this.recording||current?.activeClip!==frame.activeClip
        ||current.project!==frame.project||current.owner!==frame.owner
        ||Number($('clip-record-mode').value)!==mode)return;
  }
  this.setCursorWriting(false);
  if(!wasRecording)this.api.laneDefaults?.();
  this.send('record',[frame.focus,wasRecording?0:1,Number($('clip-record-target').value),mode],'record');
 };
 $('clip-arm-all').onchange=()=>{this.allArmed=$('clip-arm-all').checked;this.send('armall',[this.frame().focus,this.allArmed?1:0]);this.drawArms();};$('clip-arm-clear').onclick=()=>{this.allArmed=false;$('clip-arm-all').checked=false;this.send('armall',[this.frame().focus,0]);for(const route of this.arms){const[part,id]=route.split(':').map(Number);this.send('arm',[part,id,0],'arm:'+route);}this.arms.clear();this.drawArms();};
 $('clip-cursor').onchange=()=>this.setCursor(this.fromDisplay($('clip-cursor').valueAsNumber));$('cursor-write').onchange=()=>this.setCursorWriting($('cursor-write').checked);$('roll-view').onchange=()=>{this.rollCentered=false;this.drawTimeline();};$('roll-center').onclick=()=>this.centerRoll();
 $('clip-unit').onchange=()=>{this.drawTimeline();this.wholePhrase();};$('clip-zoom').onchange=()=>this.drawTimeline();
 $('clip-length-set').onclick=async()=>{const length=this.fromDisplay($('clip-length').valueAsNumber);if(!Number.isFinite(length)||length<50||length>120000)return this.api.message('Choose a valid clip length.',true);if(length<this.span()&&!await this.confirm('Shorten the clip? Events beyond its end wrap into the new length.'))return;const notes=this.performance?.notes||[];if(notePolyphony(notes,length)>MAX_PIANO_NOTES)return this.api.message('This clip length would exceed eight simultaneous notes. Move or shorten notes first.',true);this.send('loop',[this.frame().focus,length,$('clip-beat-sync').checked?1:0]);};
 $('clip-curve').onchange=()=>{this.selectionKind='point';this.curve=Number($('clip-curve').value);this.virtualCurve=null;this.selectedControl=null;this.clearPoints();this.drawAutomation();this.paintCursor();};$('curve-show-control').onclick=async()=>{const curve=this.currentCurve(),p=curve&&curveMeta(curve.target,this.performance||{});if(!p?.key||p.inactive)return this.api.message('This saved gesture has no current menu control.');try{const control=await this.api.revealControl?.(curve.target,p);if(control){control.scrollIntoView({block:'center',behavior:'smooth'});control.focus();}else this.api.message('This control is not available in the current mode or engine.');}catch(e){this.api.message(e.message,true);}};
 $('event-update').onclick=()=>{
    const found=this.note();if(!found)return;
    const next={...found.note,timeMs:this.fromDisplay($('event-start').valueAsNumber),
      durationMs:this.fromDisplay($('event-duration').valueAsNumber),velocity:Math.round($('event-velocity').valueAsNumber)};
    if(this.materialActive()){
      next.materialLane=Number($('event-lane').value);
      next.pad=$('event-pad').value===''?-1:Number($('event-pad').value);
    }else{next.note=Number($('event-note').value);next.engineEntry=Number($('event-entry').value);}
    this.editNote(next,found.id);
  };
  $('event-lane').onchange=()=>this.drawMaterialPadChoices(Number($('event-lane').value),this.note()?.note);
  $('event-delete').onclick=()=>{const n=this.note();if(n)this.editNote(n.note,n.id,true);};
 $('points-all').onclick=()=>{this.choosePoints(this.performance?.pointIds[this.curve]||[]);this.drawAutomation();};$('points-duplicate').onclick=()=>this.duplicatePoints();$('points-delete').onclick=()=>this.applyPoints(2);$('points-apply').onclick=()=>this.reshapePoints(this.fromDisplay($('points-time').valueAsNumber),$('points-value').valueAsNumber,$('points-stretch').valueAsNumber);
 $('point-update').onclick=()=>{const curve=this.performance?.automation[this.curve],i=this.pointIndex();if(!curve||i<0)return;const old=curve.points[i];curve.points[i]=[this.fromDisplay($('point-time').valueAsNumber),storageValue(curveMeta(curve.target,this.performance||{}),$('point-value').valueAsNumber)];if(!this.editPoint(curve,i,this.selectedPoint)){curve.points[i]=old;this.drawAutomation();}};$('point-delete').onclick=()=>{const c=this.performance?.automation[this.curve],i=this.pointIndex();if(c&&i>=0)this.editPoint(c,i,this.selectedPoint,true);};
 $('phrase-all').onclick=()=>this.wholePhrase();$('phrase-apply').onclick=()=>{const op=Number($('phrase-operation').value);let amount=$('phrase-amount').valueAsNumber;if([1,5,6].includes(op))amount=this.fromDisplay(amount);this.send('phrase',[this.frame().focus,op,this.fromDisplay($('phrase-start').valueAsNumber),this.fromDisplay($('phrase-end').valueAsNumber),amount,$('phrase-notes').checked?1:0,$('phrase-curves').checked?1:0,this.materialActive()||$('phrase-parts').checked?1:0,Number($('phrase-copies').value)],'phrase');};
 $('pack-file').onchange=e=>this.openCollection(e.target.files[0]);$('pack-wavs').onchange=e=>this.linkWavs(e.target.files);$('pack-export').onclick=()=>this.exportCollection();$('pack-save').onclick=()=>this.saveCollection();$('pack-import').onclick=()=>this.importCollection();$('pack-import-undo').onclick=()=>this.operation(async()=>{await this.api.connection().command('undo');this.version='';this.api.relink();});
 $('key-octave').onchange=()=>{this.releaseKeys();this.drawKeyboard();};this.drawKeyboard();
 window.addEventListener('blur',()=>this.releaseKeys());window.addEventListener('pagehide',()=>this.releaseKeys());window.addEventListener('pointercancel',()=>this.releaseKeys());
 this.bindTimeline();window.addEventListener('keydown',e=>this.editorKey(e));
 }
 observe(frame){const scaleSignature=JSON.stringify([frame.focus,frame.document.clips[0].parts.map((p,i)=>[p.root,p.scale,frame.settings[i]?.pad_mode]),this.$('roll-view').value]);if(this.scaleSignature!==scaleSignature){this.scaleSignature=scaleSignature;this.rollCentered=false;this.drawTimeline();this.releaseKeys();this.drawKeyboard();}if(this.focus!==frame.focus){this.releaseTouches();this.focus=frame.focus;this.rollCentered=false;this.selectedControl=null;this.virtualCurve=null;this.bindings.clear();this.bindingSignature=null;this.drawTimeline();}if(this.shape!==frame.document.clips[0].mode){this.shape=frame.document.clips[0].mode;this.setEditorView(this.shape==='sequence'?'sequence':'piano');this.selectedControl=null;this.virtualCurve=null;this.bindings.clear();this.bindingSignature=null;this.setCursorWriting(false);this.drawTimeline();}if(this.active!==frame.activeClip){this.closeDrawer(false);this.drag=null;this.releaseKeys();this.active=frame.activeClip;this.performance=null;this.version='';this.cursorMs=0;this.setCursorWriting(false);this.rollCentered=false;this.selectedControl=null;this.virtualCurve=null;this.selectedNote=0;this.clearPoints();this.curve=0;this.drawTimeline();}
 const entries=frame.clips||frame.occupied.map((occupied,slot)=>({slot,occupied,name:'',mode:''}));const signature=JSON.stringify(entries);
 if(signature!==this.stripSignature){this.stripSignature=signature;const strip=this.$('clip-strip');strip.replaceChildren();const dest=this.$('clip-dest'),prior=dest.value;dest.replaceChildren();
  for(const c of entries){const item=el('div');item.className='clip-tile';item.dataset.clip=c.slot;item.classList.toggle('occupied',c.occupied);const check=el('input');check.type='checkbox';check.checked=this.exportSlots.has(c.slot);check.setAttribute('aria-label','Include clip '+(c.slot+1)+' in export');check.onchange=()=>check.checked?this.exportSlots.add(c.slot):this.exportSlots.delete(c.slot);const info=el('span',(c.slot+1).toString().padStart(2,'0')+' '+(c.name||'—'));info.title=c.name||'Empty clip';const mode=el('small',c.mode||'');const launch=el('button','Launch');launch.dataset.unavailable=String(this.recording);launch.onclick=()=>this.send('c',[frame.focus,c.slot],'clip-launch');item.append(check,info,mode,launch);strip.append(item);const o=el('option',String(c.slot+1)+(c.occupied?' · '+(c.name||'occupied'):' · empty'));o.value=c.slot;dest.append(o);}
  dest.value=prior||String(entries.find(c=>!c.occupied)?.slot??0);
 }
 for(const tile of this.$('clip-strip').children)tile.classList.toggle('active',Number(tile.dataset.clip)===frame.activeClip);
 if(document.activeElement!==this.$('clip-name'))this.$('clip-name').value=this.clip().name||'';
 const material=this.materialActive(),lane=this.materialLane();
 const stamp=material?[frame.project,frame.owner,frame.activeClip,lane,this.materialMap(lane)?.token].join(':'):'';
 if(stamp!==this.materialStamp){
   this.materialStamp=stamp;this.drag=null;this.rollCentered=false;
   if(this.note()&&!this.noteVisible(this.note().note))this.selectedNote=0;
   this.drawTimeline();
 }
 this.$('editor-piano').textContent=material?'Pad roll / motion':'Notes / motion';
 this.$('roll-view').closest('label').hidden=material;
 this.$('roll-center').textContent=material?'Center pads':'Center notes';
 this.$('tool-keys').hidden=material;
 const transpose=this.$('phrase-operation').querySelector('[value="3"]');
 transpose.disabled=material;
 if(material&&this.$('phrase-operation').value==='3')this.$('phrase-operation').value='1';
 this.$('phrase-parts').closest('label').hidden=material;
 this.$('editor-sequence').hidden=!frame.document.clips[0].sequence;this.drawArms();
 }
 async status(s){this.updateHistory(s.history);if(!this.transportPending||!this.api.pending()){this.playing=!!s.playing;this.transportPending=false;}this.recording=!!s.recording;this.captureMask=s.recordMask??3;if(this.recording&&this.cursorWriting)this.setCursorWriting(false);this.clipClock.ingest(s);const read=s.readout,frameNow=this.frame();if(read&&read.clip===frameNow?.activeClip&&read.part===frameNow.focus&&read.patch===frameNow.patches[frameNow.focus]&&Array.isArray(read.bindings)){this.bindings=new Map(read.bindings.map(b=>[b[0],bindingTarget(b)]));const signature=JSON.stringify(read.bindings);if(signature!==this.bindingSignature){this.bindingSignature=signature;this.drawArms();this.followControl();this.drawCurveOptions();this.drawAutomation();this.api.refreshValues?.();}}
 const mode=this.$('clip-record-mode'),capture=this.$('clip-record-target');
 if(s.recordMode===0||s.recordMode===1){
  this.recordModeReady=true;
  if(!this.api.pending())mode.value=String(s.recordMode);
 }
 this.recordedContent=(s.noteCount??0)>0||(s.pointCount??0)>0;
 for(const field of [mode,capture]){
  field.dataset.unavailable=String(this.recording||!this.recordModeReady);
  field.disabled=field.dataset.unavailable==='true'||!this.api.linked();
 }
 this.$('clip-record').dataset.unavailable=String(!this.recordModeReady);
 if(this.recording&&s.recordMask)capture.value=s.recordMask;
 this.$('clip-record').textContent=this.recording?'Finish take':'Record';
 this.$('clip-record').setAttribute('aria-pressed',String(this.recording));
 this.$('clip-state').textContent=this.recording?(s.recordOverdub?'RECORDING · Overdub':'RECORDING · Replace'):`${s.noteCount??0} notes · ${s.pointCount??0} points`;
 this.$('clip-position').textContent=(s.playing||s.recording?'Playing · ':'Stopped · ')+this.toDisplay(s.positionMs||0)+(this.unit()==='beats'?' beats':' ms');
 for(const button of this.root.querySelectorAll('#clip-strip button'))button.dataset.unavailable=String(this.recording);
 for(const id of ['phrase-apply','clip-length-set'])this.$(id).dataset.unavailable=String(this.recording||!this.performance);for(const id of ['event-update','event-delete'])this.$(id).dataset.unavailable=String(this.recording||!this.note());for(const id of ['point-update','point-delete'])this.$(id).dataset.unavailable=String(this.recording||this.virtualCurve||this.pointIndex()<0);
 if(!s.performance||s.performanceVersion===this.version||this.loading||this.drag||this.api.pending())return;
 this.loading=true;try{const p=validPerformance(await(await this.api.connection().file(s.performance)).json());const frame=this.frame();if(!frame||(frame.project!==undefined&&p.project!==frame.project)||(frame.owner!==undefined&&p.owner!==frame.owner)||p.clip!==frame.activeClip||p.clip!==s.activeClip||p.client!==this.api.connection().client||p.epoch!==this.api.connection().epoch||BigInt(p.revision)<this.api.minimumRevision()||this.drag||this.api.pending())return;
  this.performance=p;this.prunePoints();this.version=s.performanceVersion;this.cursorMs=Math.min(this.cursorMs,this.span()-1);this.followControl();this.drawTimeline();this.api.refreshValues?.();if(this.phraseClip!==p.clip){this.phraseClip=p.clip;this.wholePhrase();}
 }catch(e){this.api.message(e.message,true);}finally{this.loading=false;}
 }
 note(){const i=this.performance?.noteIds.indexOf(this.selectedNote)??-1;return i>=0?{note:this.performance.notes[i],id:this.selectedNote,index:i}:null;}
 pointIndex(){if(!this.selectedPoint)return -1;return this.performance?.pointIds[this.curve]?.indexOf(this.selectedPoint)??-1;}
 dimensions(){return {width:Math.max(100,this.$('clip-note-scroll').clientWidth)*Number(this.$('clip-zoom').value),rows:this.clip()?.parts.length||1};}
 timeX(time){return 8+time/this.span()*(this.dimensions().width-16);}
 xTime(event,canvas){const box=canvas.getBoundingClientRect(),scale=box.width/this.dimensions().width;return this.snap(Math.max(0,Math.min(1,(event.clientX-box.left-8*scale)/(box.width-16*scale)))*this.span());}
 materialActive(){return this.clip()?.mode==='material';}
 materialLane(){const frame=this.frame();return (frame?.patches[frame.focus]??0)+1;}
 materialMap(lane=this.materialLane()){return this.frame()?.materialPads?.[lane-1];}
 highlightMaterialPad(pad){
  const y=materialPadLayout(this.materialMap()).y(pad),scroll=this.$('clip-note-scroll');
  if(y<scroll.scrollTop||y+PIANO_ROW>scroll.scrollTop+scroll.clientHeight)scroll.scrollTop=Math.max(0,y-scroll.clientHeight/2);
 }
 noteVisible(note){return this.materialActive()?isMaterialEvent(note)&&note.materialLane===this.materialLane():
    this.$('roll-view').value==='all'||(note.part||0)===(this.frame()?.focus||0);}
 pianoLayout(part=this.frame()?.focus||0){const frame=this.frame(),parts=this.clip()?.parts||[],own=parts[part]||{},notes=(this.performance?.notes||[]).filter(n=>this.noteVisible(n)).map(n=>n.note),all=this.$('roll-view').value==='all'?parts.map(p=>[p.root??60,p.scale??0]):[];return pianoLayout(own.root??60,own.scale??0,notes,all);}
 rollLayout(part){return this.materialActive()?materialPadLayout(this.materialMap()):this.pianoLayout(part);}
 centerRoll(){if(this.materialActive()){
  const selected=this.note()?.note,pad=selected?.materialLane===this.materialLane()?selected.pad:
    this.performance?.notes.find(n=>this.noteVisible(n))?.pad;
  if(pad!==undefined)this.highlightMaterialPad(pad);
  else this.$('clip-note-scroll').scrollTop=0;
  this.$('piano-key-scroll').scrollTop=this.$('clip-note-scroll').scrollTop;
  this.rollCentered=true;return;
 }const scroll=this.$('clip-note-scroll'),notes=this.performance?.notes.filter(n=>this.noteVisible(n))||[],root=this.clip()?.parts[this.frame()?.focus||0]?.root??60,pitch=notes.length?notes.reduce((n,p)=>n+p.note,0)/notes.length:root,layout=this.pianoLayout();const nearest=layout.pitches.reduce((a,b)=>Math.abs(b-pitch)<Math.abs(a-pitch)?b:a,root);scroll.scrollTop=Math.max(0,layout.y(nearest)-scroll.clientHeight/2+PIANO_ROW/2);this.$('piano-key-scroll').scrollTop=scroll.scrollTop;this.rollCentered=true;}
 drawTimeline(){const material=this.materialActive(),layout=this.rollLayout(),PIANO_HEIGHT=layout.height,rowY=layout.y;
 const caption=this.$('roll-scale');caption.textContent=material?'L'+this.materialLane()+' · PAD':noteName(layout.root)+' · '+layout.shortLabel;
 caption.title=material?'Material lane '+this.materialLane():'Part '+('ABCD'[this.frame()?.focus||0])+' · '+noteName(layout.root)+' · '+layout.label;
 this.$('clip-notes').setAttribute('aria-label',material?'Material pad roll':'Piano roll of recorded notes');const scroller=this.$('clip-note-scroll');this.root.style.setProperty('--roll-gutter',Math.max(0,scroller.offsetWidth-scroller.clientWidth)+'px');const p=this.performance,canvas=this.$('clip-notes'),ruler=this.$('clip-ruler'),keys=this.$('piano-keys'),{width}=this.dimensions();canvas.setAttribute('viewBox',`0 0 ${width} ${PIANO_HEIGHT}`);canvas.style.width=width+'px';canvas.setAttribute('height',PIANO_HEIGHT);canvas.replaceChildren();ruler.setAttribute('viewBox',`0 0 ${width} 28`);ruler.style.width=width+'px';ruler.setAttribute('height',28);ruler.replaceChildren();keys.setAttribute('viewBox',`0 0 54 ${PIANO_HEIGHT}`);keys.setAttribute('height',PIANO_HEIGHT);keys.replaceChildren();
  for(const row of material?layout.rows:layout.pitches){
    const y=rowY(row),black=material?Math.floor(materialCellIndex(row)/8)%2===1:[1,3,6,8,10].includes(row%12);
    const style=(black?' black':'')+(!layout.allowed.has(row)?' outside-scale':'');
    const boundary=material?materialCellIndex(row)%8===0:(row-layout.root)%12===0;
    canvas.append(svg('rect',{x:0,y,width,height:PIANO_ROW,class:'pitch-row'+style+(boundary?' octave':''),...(material?{'data-pad-row':row}:{})}));
    keys.append(svg('rect',{x:0,y,width:54,height:PIANO_ROW,class:'piano-key'+style}));
    if(material||layout.scale!==0||row%12===0||row%12===5){
      const label=svg('text',{x:5,y:y+11});label.textContent=material?materialPadLabel(row):noteName(row);keys.append(label);
    }
  }
  const divisions=this.unit()==='beats'?Math.min(128,Math.ceil(this.span()*this.tempo()/60000)):Math.min(100,Math.ceil(this.span()/100));
  for(let i=0;i<=divisions;i++){const time=this.span()*i/Math.max(1,divisions),x=this.timeX(time);canvas.append(svg('line',{x1:x,x2:x,y1:0,y2:PIANO_HEIGHT,class:'time-grid'}));ruler.append(svg('line',{x1:x,x2:x,y1:20,y2:28,class:'ruler-tick'}));if(i%Math.max(1,Math.ceil(divisions/Math.max(1,Math.floor(width/60))))===0||i===divisions){const label=svg('text',{x:x+3,y:14});label.textContent=String(this.toDisplay(time));ruler.append(label);}}
  if(p)p.notes.forEach((note,i)=>{if(!this.noteVisible(note))return;const x=this.timeX(note.timeMs),w=Math.max(5,note.durationMs/this.span()*(width-16)),y=rowY(material?note.pad:note.note)+1,group=svg('g',{'data-note':p.noteIds[i],'data-part':note.part||0,...(material?{'data-material-pad':note.pad,'data-lane':note.materialLane}:{}),class:'note-event'+(p.noteIds[i]===this.selectedNote?' selected':'')});group.append(svg('rect',{x,y,width:w,height:PIANO_ROW-2,rx:1}));if(w>36){const text=svg('text',{x:x+4,y:y+10});text.textContent=material?materialPadLabel(note.pad):noteName(note.note);group.append(text);}group.append(svg('rect',{x:x+w-5,y,width:5,height:PIANO_ROW-2,class:'note-end','data-resize':'true'}));canvas.append(group);});
  canvas.append(svg('rect',{id:'phrase-selection',x:this.timeX(this.fromDisplay(this.$('phrase-start').valueAsNumber)),y:0,width:Math.max(0,this.fromDisplay(this.$('phrase-end').valueAsNumber)-this.fromDisplay(this.$('phrase-start').valueAsNumber))/this.span()*(width-16),height:PIANO_HEIGHT,class:'phrase-selection'}));
  this.noteCursor=svg('line',{y1:0,y2:PIANO_HEIGHT,class:'edit-cursor'});canvas.append(this.noteCursor);this.rulerCursor=svg('path',{class:'edit-cursor-head'});ruler.append(this.rulerCursor);this.playhead=svg('line',{y1:0,y2:PIANO_HEIGHT,class:'timeline-playhead',visibility:'hidden'});canvas.append(this.playhead);
  if(document.activeElement!==this.$('clip-length'))this.$('clip-length').value=this.toDisplay(this.span());this.$('clip-beat-sync').checked=p?.loop.timing!=='free';this.drawNoteFields();this.drawCurveOptions();this.drawAutomation();this.paintCursor();if(!this.rollCentered)this.centerRoll();
 }
 drawMaterialPadChoices(lane,note){
  const select=this.$('event-pad'),value=select.value;
  const map=this.materialMap(lane);
  const keep=note?.materialLane===lane?note.pad:null;
  const options=materialPadLayout(map).rows.filter(pad=>Boolean(map?.cells[materialCellIndex(pad)])||pad===keep);
  const signature=[lane,map?.token,keep].join(':');
  if(select.dataset.choices!==signature){
    select.dataset.choices=signature;select.replaceChildren();
    const placeholder=el('option','Choose pad');placeholder.value='';placeholder.disabled=true;select.append(placeholder);
    for(const pad of options){const cell=map?.cells[materialCellIndex(pad)],option=el('option',
      materialPadLabel(pad)+(cell?.[2]?' · '+(cell[2]>0?'+':'')+cell[2]+' st':cell?'':' · empty'));
      option.value=pad;select.append(option);}
    select.value=keep!==null?String(keep):options.some(pad=>String(pad)===value)?value:'';
  }
 }
 drawNoteFields(){
  const n=this.note(),$=this.$,material=this.materialActive();
  for(const id of ['event-note','event-entry'])$(id).closest('label').hidden=material;
  for(const id of ['event-lane','event-pad'])$(id).closest('label').hidden=!material;
  if(material){
    const stamp=n?.id??0;
    if(this.materialInspectorStamp!==stamp){
      this.materialInspectorStamp=stamp;$('event-lane').value=String(n?.note.materialLane??this.materialLane());
      $('event-pad').dataset.choices='';$('event-pad').value='';
    }
    this.drawMaterialPadChoices(Number($('event-lane').value),n?.note);
    for(const id of ['event-update','event-delete']){
      const button=$(id);button.dataset.unavailable=String(this.recording||!n);
      button.disabled=this.recording||!n||!this.api.linked();
    }
    $('tool-note').textContent=n?'Pad · '+materialPadLabel(n.note.pad):'Pad event';
    $('clip-event-label').textContent=n?'Lane '+n.note.materialLane+' · '+materialPadLabel(n.note.pad):'Select a pad event';
    $('event-update').textContent='Update event';$('event-delete').textContent='Delete event';
    for(const [id,value] of [['event-start',n?this.toDisplay(n.note.timeMs):0],['event-duration',n?this.toDisplay(n.note.durationMs):0],['event-velocity',n?.note.velocity??100]])
      if(document.activeElement!==$(id))$(id).value=value;
    return;
  }
  this.materialInspectorStamp=undefined;
  $('event-update').textContent='Update note';$('event-delete').textContent='Delete note';
  const layout=this.pianoLayout(n?.note.part??this.frame()?.focus??0),select=$('event-note'),choices=[...layout.allowed].sort((a,b)=>a-b);if(n&&!layout.allowed.has(n.note.note))choices.push(n.note.note);const signature=choices.join(',');if(select.dataset.choices!==signature){select.dataset.choices=signature;select.replaceChildren();choices.sort((a,b)=>a-b).forEach(note=>{const option=el('option',noteName(note)+(layout.allowed.has(note)?'':' · outside scale'));option.value=note;select.append(option);});}for(const id of['event-update','event-delete']){const button=$(id);button.dataset.unavailable=String(this.recording||!n);button.disabled=this.recording||!n||!this.api.linked();}if($('tool-note'))$('tool-note').textContent=n?'Note · '+noteName(n.note.note):'Note';$('event-entry').value=String(n?.note.engineEntry??255);$('clip-event-label').textContent=n?`${'ABCD'[n.note.part||0]} · ${noteName(n.note.note)} · ${n.note.engineEntry<8?'E'+(n.note.engineEntry+1):'lane engine'}`:'Select a note';for(const[id,value]of [['event-start',n?this.toDisplay(n.note.timeMs):0],['event-duration',n?this.toDisplay(n.note.durationMs):0],['event-note',n?.note.note??60],['event-velocity',n?.note.velocity??100]])if(document.activeElement!==$(id))$(id).value=value;}
 currentCurve(){return this.virtualCurve||this.performance?.automation[this.curve];}
 drawCurveOptions(){const select=this.$('clip-curve'),curves=this.performance?.automation||[],signature=JSON.stringify([curves.map(c=>c.target),this.virtualCurve?.target,this.performance?.layers]);if(signature===this.curveSignature){select.value=String(this.virtualCurve?-1:this.curve);return;}this.curveSignature=signature;select.replaceChildren();curves.forEach((c,i)=>{const o=el('option',curveLabel(c.target,this.performance||{}));o.value=i;select.append(o);});if(this.virtualCurve){const o=el('option',curveLabel(this.virtualCurve.target,this.performance||{})+' · no points');o.value=-1;select.append(o);}this.curve=Math.min(this.curve,Math.max(0,curves.length-1));select.value=String(this.virtualCurve?-1:this.curve);}
 drawAutomation(){const canvas=this.$('clip-automation'),{width}=this.dimensions(),curve=this.currentCurve();canvas.setAttribute('viewBox',`0 0 ${width} 140`);canvas.style.width=width+'px';canvas.setAttribute('height',140);canvas.replaceChildren();this.curveCursor=svg('line',{y1:0,y2:140,class:'edit-cursor'});this.curvePlayhead=svg('line',{y1:0,y2:140,class:'timeline-playhead',visibility:'hidden'});
  if(curve){const context=this.performance||{},bounds=curveBounds(curve,context),meta=curveMeta(curve.target,context),height=112,min=bounds.min,max=bounds.max,y=v=>126-(menuValue(meta,v)-min)/Math.max(.00001,max-min)*height;let d='';const stride=Math.max(1,Math.ceil(curve.points.length/1000));curve.points.forEach((p,i)=>{if(i%stride&&i!==curve.points.length-1)return;if(!i)d=`M${this.timeX(p[0])},${y(p[1])}`;else d+=bounds.discrete?`H${this.timeX(p[0])}V${y(p[1])}`:`L${this.timeX(p[0])},${y(p[1])}`;});canvas.append(svg('path',{d,class:'automation-line'}));
   for(const w of curve.windows||[])canvas.append(svg('rect',{x:this.timeX(w[0]),y:4,width:Math.max(2,w[1]/this.span()*(width-16)),height:132,class:'touch-window'}));curve.points.forEach((p,i)=>{const id=this.virtualCurve?0:this.performance.pointIds[this.curve]?.[i];if(i%stride&&!this.selectedPoints.has(id))return;const dot=svg('circle',{cx:this.timeX(p[0]),cy:y(p[1]),r:5,class:id&&this.selectedPoints.has(id)?'selected':id?'':'pending-point'});if(id)dot.dataset.point=id;canvas.append(dot);});const index=this.virtualCurve?-1:this.pointIndex();if(index>=0){if(document.activeElement!==this.$('point-time'))this.$('point-time').value=this.toDisplay(curve.points[index][0]);const value=this.$('point-value');value.min=min;value.max=max;value.step=bounds.step;if(document.activeElement!==value)value.value=menuValue(meta,curve.points[index][1]);this.$('point-value-label').textContent=bounds.labels?.[Math.round(value.value)]||meta?.unit||'';}
  }for(const id of['point-update','point-delete']){const button=this.$(id),unavailable=this.recording||!!this.virtualCurve||this.pointIndex()<0;button.dataset.unavailable=String(unavailable);button.disabled=unavailable||!this.api.linked();}if(this.drag?.type==='pointbox')canvas.append(svg('rect',{x:Math.min(this.drag.x,this.drag.endX??this.drag.x),y:Math.min(this.drag.y,this.drag.endY??this.drag.y),width:Math.abs((this.drag.endX??this.drag.x)-this.drag.x),height:Math.abs((this.drag.endY??this.drag.y)-this.drag.y),class:'point-box'}));canvas.append(this.curveCursor,this.curvePlayhead);this.paintPointSelection();this.paintCursor();
 }
 editNote(note,id,deleted=false){const material=this.materialActive();if(!Number.isFinite(note.timeMs)||!Number.isFinite(note.durationMs)||note.timeMs<0||note.timeMs>=this.span()||note.durationMs<1||note.durationMs>this.span()||(!material&&(!Number.isInteger(note.note)||note.note<0||note.note>127))||!Number.isInteger(note.velocity)||note.velocity<1||note.velocity>127)return this.api.message('Choose a valid note, duration and start within the loop.',true);
  const original=id?this.performance.notes[this.performance.noteIds.indexOf(id)]:null;
  const map=material?this.materialMap(note.materialLane):null;
  if(material&&(!isMaterialEvent(note)||!deleted&&(!original||original.pad!==note.pad||original.materialLane!==note.materialLane)&&!map?.cells[materialCellIndex(note.pad)])){
    this.drawTimeline();return this.api.message('Choose a mapped pad in that Material lane.',true);
  }
  const layout=material?null:this.pianoLayout?.(note.part??0);if(!deleted&&layout&&!layout.allowed.has(note.note)&&(!original||original.note!==note.note))return this.api.message('Choose a note in this part’s root and scale.',true);
  const notes=this.performance.notes.filter((_,i)=>!id||this.performance.noteIds[i]!==id);if(!deleted&&notePolyphony([...notes,note],this.span())>MAX_PIANO_NOTES){this.drawTimeline();return this.api.message('Eight simultaneous notes maximum across all parts, including the clip boundary. Shorten or move a note first.',true);}
  this.send(material?'materialnote':'note',material?materialNotePayload(note,id,deleted,map?.token):notePayload(note,id,deleted),'note:'+id);if(id){const at=this.performance.noteIds.indexOf(id);if(at>=0){if(deleted){this.performance.notes.splice(at,1);this.performance.noteIds.splice(at,1);this.selectedNote=0;}else this.performance.notes[at]=note;}}this.drawTimeline();
 }
 editPoint(curve,index,id,deleted=false){const bounds=curveBounds(curve,this.performance||{}),point=curve.points[index];if(!point||!Number.isFinite(point[0])||!Number.isFinite(point[1])||point[0]<0||point[0]>=this.span()||menuValue(curveMeta(curve.target,this.performance||{}),point[1])<bounds.min||menuValue(curveMeta(curve.target,this.performance||{}),point[1])>bounds.max){this.api.message('Choose a point inside the loop and parameter range.',true);return false;}if(!deleted&&curve.windows?.length&&!curve.windows.some(w=>(curve.points[index][0]-w[0]+this.span())%this.span()<w[1])){this.api.message('Keep the point inside its take’s shaded interval.',true);return false;}if(bounds.discrete)point[1]=storageValue(curveMeta(curve.target,this.performance||{}),Math.round(menuValue(curveMeta(curve.target,this.performance||{}),point[1])));this.send('point',pointPayload(curve,index,id,deleted),'point:'+id);if(deleted){curve.points.splice(index,1);this.performance.pointIds[this.curve].splice(index,1);this.clearPoints();}this.drawAutomation();return true;}
 clearPoints(){this.selectedPoint=0;this.selectedPoints?.clear();}
 choosePoints(ids,primary=0){const filtered=[...new Set(ids)].filter(id=>id>0);if(filtered.length>256){this.api.message('Select at most 256 points at once.',true);return false;}this.selectedPoints=new Set(filtered);this.selectedPoint=this.selectedPoints.has(primary)?primary:filtered[0]||0;return true;}
 prunePoints(){const ids=new Set(this.performance?.pointIds[this.curve]||[]);this.choosePoints([...(this.selectedPoints||[])].filter(id=>ids.has(id)),this.selectedPoint);}
 pointSelection(){const curve=this.currentCurve(),ids=this.performance?.pointIds[this.curve]||[];return !curve||this.virtualCurve?[]:curve.points.map((p,i)=>({id:ids[i],time:p[0],value:p[1]})).filter(p=>this.selectedPoints.has(p.id));}
 paintPointSelection(){const count=this.pointSelection().length,unavailable=this.recording||!this.api.linked()||!count||!!this.virtualCurve;this.$('point-count').textContent=count+' selected';this.$('tool-point').textContent=count>1?'Points ('+count+')':'Point';this.$('point-single').hidden=count>1;this.$('point-group').hidden=count<2;
  for(const id of['points-duplicate','points-delete','points-apply']){const b=this.$(id);b.dataset.unavailable=String(unavailable);b.disabled=unavailable;}const all=this.$('points-all');all.dataset.unavailable=String(this.recording||!!this.virtualCurve||!this.currentCurve()?.points.length);all.disabled=all.dataset.unavailable==='true'||!this.api.linked();}
 applyPoints(operation=0,changes=this.pointSelection()){
  const curve=this.currentCurve();if(this.recording||!curve||this.virtualCurve||!changes.length||!this.api.linked())return;
  const bounds=curveBounds(curve,this.performance||{}),meta=curveMeta(curve.target,this.performance||{}),span=this.span();
  if(changes.length>256)return this.api.message('Select at most 256 points at once.',true);
  if(operation!==2&&changes.some(p=>!Number.isFinite(p.time)||!Number.isFinite(p.value)||p.time<0||p.time>=span||menuValue(meta,p.value)<bounds.min||menuValue(meta,p.value)>bounds.max||(curve.windows?.length&&!curve.windows.some(w=>(p.time-w[0]+span)%span<w[1]))))return this.api.message('Keep selected points inside the clip, parameter limits and their take’s shaded intervals.',true);
  const token=++this.gesture,part=this.frame().focus;this.send('points',[part,0,token,operation,changes.length],'points:'+token+':begin');
  for(let i=0;i<changes.length;i+=3)this.send('points',[part,1,token,...changes.slice(i,i+3).flatMap(p=>[p.id,Math.round(p.time),p.value])],'points:'+token+':'+i);
  this.send('points',[part,2,token],'points:'+token+':end');this.version='';this.clearPoints();this.drawAutomation();this.api.message(operation===1?'Duplicating selected points…':operation===2?'Deleting selected points…':'Updating selected points…');
 }
 reshapePoints(dt,dv,scale=1){if(![dt,dv,scale].every(Number.isFinite)||scale<.0625||scale>16)return this.api.message('Choose a valid time shift, value shift and stretch factor.',true);const points=this.pointSelection(),anchor=Math.min(...points.map(p=>p.time)),curve=this.currentCurve(),meta=curve&&curveMeta(curve.target,this.performance||{}),bounds=curve&&curveBounds(curve,this.performance||{});this.applyPoints(0,points.map(p=>{const v=menuValue(meta,p.value)+dv;return{...p,time:Math.round(anchor+(p.time-anchor)*scale+dt),value:storageValue(meta,bounds.discrete?Math.round(v):v)};}));}
 duplicatePoints(){const points=this.pointSelection();if(!points.length)return;const gap=Number(this.$('clip-snap').value)>0?this.fromDisplay(Number(this.$('clip-snap').value)):10,offset=Math.max(...points.map(p=>p.time))-Math.min(...points.map(p=>p.time))+gap;this.applyPoints(1,points.map(p=>({...p,time:p.time+offset})));}
 updateHistory(history){const labels=['edit','point','note','parameter gesture','clip length','range edit','clear recording','point selection','duplicate points','delete points'];for(const[id,key]of[['clip-undo','undo'],['clip-redo','redo']]){const button=this.$(id),disabled=this.recording||history?.[key]===false||key==='redo'&&!history?.redo;button.textContent=(key==='undo'?'Undo ':'Redo ')+(labels[history?.action]||'edit');button.dataset.unavailable=String(disabled);button.disabled=disabled||!this.api.linked();}}
 editorKey(e){
  if(e.defaultPrevented||e.isComposing||e.altKey||e.target?.closest?.('dialog'))return;
  const field=e.target?.closest?.('input,select,textarea,[contenteditable="true"]');
  if((e.ctrlKey||e.metaKey)&&!field&&['z','y'].includes(e.key.toLowerCase())){const redo=e.key.toLowerCase()==='y'||e.shiftKey,button=this.$(redo?'clip-redo':'clip-undo');if(!button.disabled){e.preventDefault();button.click();}return;}
  if(e.ctrlKey||e.metaKey)return;
  if(field){if(e.key!=='Enter'||field.type==='range'||!this.root.contains(field))return;
   const id=field.id,button=id.startsWith('event-')?'event-update':id.startsWith('point-')?'point-update':id==='clip-length'||id==='clip-beat-sync'?'clip-length-set':id.startsWith('phrase-')?'phrase-apply':id==='clip-name'?'clip-rename':null;
   if(button&&!this.$(button).disabled){e.preventDefault();this.$(button).click();}else if(!button&&field.type==='number'){e.preventDefault();field.blur();}return;
  }
  if(e.code==='Space'||e.key===' '){if(this.api.linked()&&!e.repeat){e.preventDefault();this.playing=!this.playing;this.transportPending=true;this.send('play',[this.frame().focus,this.playing?1:0],'transport');}else if(this.api.linked())e.preventDefault();return;}
  if(this.editorView!=='piano'||this.recording||!this.performance||!this.api.linked())return;
  const point=this.selectionKind==='point',note=this.note(),curve=this.currentCurve(),index=this.pointIndex();
  if(['Delete','Backspace'].includes(e.key)&&!e.repeat){
   if(point&&this.selectedPoints?.size>1){e.preventDefault();this.applyPoints(2);}
   else if(point&&curve&&!this.virtualCurve&&index>=0){e.preventDefault();this.editPoint(curve,index,this.selectedPoint,true);}
   else if(!point&&note){e.preventDefault();this.editNote(note.note,note.id,true);}
  }else if(e.key==='Escape'&&point){this.clearPoints();this.drawAutomation();}
  else if(e.key==='Enter'&&((point&&index>=0)||(!point&&note))){e.preventDefault();this.toggleDrawer(point?'point':'note');}
 }
 bindTimeline(){const notes=this.$('clip-notes'),curve=this.$('clip-automation'),ruler=this.$('clip-ruler');
  const rulerSeek=e=>{if(!this.recording&&this.api.linked())this.setCursor(Math.min(this.span()-1,this.xTime(e,ruler)));};ruler.onpointerdown=e=>{ruler.setPointerCapture(e.pointerId);this.rulerDrag=e.pointerId;rulerSeek(e);};ruler.onpointermove=e=>{if(this.rulerDrag===e.pointerId)rulerSeek(e);};ruler.onpointerup=ruler.onpointercancel=()=>{this.rulerDrag=null;};ruler.onkeydown=e=>{const step=Number(this.$('clip-snap').value)>0?this.fromDisplay(Number(this.$('clip-snap').value)):this.fromDisplay(this.unit()==='beats'?.25:10);if(['ArrowLeft','ArrowRight','Home','End'].includes(e.key)){e.preventDefault();this.setCursor(e.key==='Home'?0:e.key==='End'?this.span()-1:this.cursorMs+(e.key==='ArrowLeft'?-step:step));}};
  const scrolls=['clip-note-scroll','clip-ruler-scroll','clip-curve-scroll'].map(id=>this.$(id));for(const scroller of scrolls)scroller.onscroll=()=>{for(const other of scrolls)if(other!==scroller&&other.scrollLeft!==scroller.scrollLeft)other.scrollLeft=scroller.scrollLeft;if(scroller.id==='clip-note-scroll')this.$('piano-key-scroll').scrollTop=scroller.scrollTop;};this.$('piano-key-scroll').onwheel=e=>{e.preventDefault();this.$('clip-note-scroll').scrollTop+=e.deltaY;};
  notes.ondblclick=e=>{if(this.recording||!this.performance||e.target.closest('[data-note]'))return;const box=notes.getBoundingClientRect(),layout=this.rollLayout(),row=layout.at((e.clientY-box.top)*layout.height/box.height);
   if(!layout.allowed.has(row))return;
   const event={part:this.frame().focus,timeMs:Math.min(this.span()-1,this.xTime(e,notes)),durationMs:Math.min(250,this.span()),velocity:100};
   if(this.materialActive()){event.materialLane=this.materialLane();event.pad=row;this.api.materialSelect?.(row);}
   else{event.note=row;event.pad=255;}
   this.editNote(event,0);};
  notes.onpointerdown=e=>{if(e.button!==0||this.recording||!this.performance)return;const id=Number(e.target.closest('[data-note]')?.dataset.note)||0;this.selectedNote=id;this.selectionKind='note';notes.focus({preventScroll:true});this.drawNoteFields();const found=this.note();if(found&&this.materialActive())this.api.materialSelect?.(found.note.pad);if(!found&&!e.shiftKey){this.setCursor(Math.min(this.span()-1,this.xTime(e,notes)));return;}this.drag={type:found?'note':'phrase',id,original:found?clone(found.note):null,layout:found?this.rollLayout(found.note.part??0):null,start:this.xTime(e,notes),x:e.clientX,y:e.clientY,resize:e.target.dataset.resize==='true',pointer:e.pointerId};notes.setPointerCapture(e.pointerId);if(found)this.drawTimeline();};
  notes.onpointermove=e=>{const drag=this.drag;if(!drag||drag.pointer!==e.pointerId)return;if(drag.type==='phrase'){const end=this.xTime(e,notes);this.$('phrase-start').value=this.toDisplay(Math.min(drag.start,end));this.$('phrase-end').value=this.toDisplay(Math.max(drag.start,end));this.drawTimeline();return;}if(drag.type!=='note')return;const delta=this.xTime(e,notes)-drag.start,note={...drag.original};if(drag.resize)note.durationMs=Math.max(1,Math.min(this.span(),drag.original.durationMs+delta));else{note.timeMs=Math.max(0,Math.min(this.span()-1,drag.original.timeMs+delta));const layout=drag.layout||this.pianoLayout(note.part??0),dy=Math.round((e.clientY-drag.y)/PIANO_ROW);if(dy){
    if(this.materialActive()){const pad=layout.at(layout.y(drag.original.pad)+dy*PIANO_ROW);
      if(layout.allowed.has(pad))note.pad=pad;else note.pad=drag.original.pad;
    }else{const row=layout.pitches.indexOf(drag.original.note),pitch=layout.pitches[Math.max(0,Math.min(layout.pitches.length-1,row+dy))];note.note=layout.nearest(pitch);}
   }}const index=this.performance.noteIds.indexOf(drag.id);if(index>=0)this.performance.notes[index]=note;this.drawTimeline();};
  const finish=e=>{const drag=this.drag;if(!drag||drag.pointer!==e.pointerId)return;this.drag=null;if(drag.type==='note'){const found=this.note();if(found){const next=clone(found.note);this.performance.notes[found.index]=drag.original;this.editNote(next,drag.id);if(this.materialActive())this.api.materialSelect?.(next.pad);}}else if(drag.type==='point'){const c=this.currentCurve(),i=this.pointIndex();if(i>=0)this.editPoint(c,i,drag.id);}};notes.onpointerup=finish;notes.onpointercancel=()=>{this.drag=null;this.version='';};
  curve.ondblclick=e=>{const c=this.currentCurve();if(!c||this.virtualCurve||this.recording)return;const b=curveBounds(c,this.performance||{}),box=curve.getBoundingClientRect(),value=Math.max(b.min,Math.min(b.max,b.max-((e.clientY-box.top)/box.height*140-14)/112*(b.max-b.min)));c.points.push([Math.min(this.span()-1,this.xTime(e,curve)),storageValue(curveMeta(c.target,this.performance||{}),b.discrete?Math.round(value):value)]);if(!this.editPoint(c,c.points.length-1,0)){c.points.pop();this.drawAutomation();}};
  curve.onpointerdown=e=>{if(e.button!==0||this.recording)return;const target=e.target.closest('[data-point]'),id=Number(target?.dataset.point)||0;this.selectionKind='point';curve.focus({preventScroll:true});
   if(!target){if(e.shiftKey&&!this.currentCurve())return;if(!e.shiftKey){this.clearPoints();this.setCursor(Math.min(this.span()-1,this.xTime(e,curve)));return;}const box=curve.getBoundingClientRect();this.clearPoints();this.drag={type:'pointbox',x:(e.clientX-box.left)*this.dimensions().width/box.width,y:(e.clientY-box.top)*140/box.height,pointer:e.pointerId};curve.setPointerCapture(e.pointerId);this.drawAutomation();return;}
   if(e.ctrlKey||e.metaKey){const ids=new Set(this.selectedPoints);ids.has(id)?ids.delete(id):ids.add(id);this.choosePoints([...ids],id);this.drawAutomation();return;}
   if(e.shiftKey&&this.selectedPoint){const ids=this.performance.pointIds[this.curve],a=ids.indexOf(this.selectedPoint),b=ids.indexOf(id);this.choosePoints(ids.slice(Math.min(a,b),Math.max(a,b)+1),id);this.drawAutomation();return;}
   if(!this.selectedPoints.has(id))this.choosePoints([id],id);else this.selectedPoint=id;
   const pointIndex=this.pointIndex();if(pointIndex>=0)this.cursorMs=this.currentCurve().points[pointIndex][0];this.setCursorWriting(true);
   this.drag={type:'point',id,pointer:e.pointerId,original:this.pointSelection(),start:this.xTime(e,curve),y:e.clientY};curve.setPointerCapture(e.pointerId);this.drawAutomation();
  };
  curve.onpointermove=e=>{const drag=this.drag;if(!drag||drag.pointer!==e.pointerId)return;const c=this.currentCurve(),bounds=curveBounds(c,this.performance||{}),meta=curveMeta(c.target,this.performance||{}),box=curve.getBoundingClientRect();
   if(drag.type==='pointbox'){drag.endX=(e.clientX-box.left)*this.dimensions().width/box.width;drag.endY=(e.clientY-box.top)*140/box.height;const minX=Math.min(drag.x,drag.endX),maxX=Math.max(drag.x,drag.endX),minY=Math.min(drag.y,drag.endY),maxY=Math.max(drag.y,drag.endY);this.choosePoints(c.points.map((p,i)=>({p,id:this.performance.pointIds[this.curve][i]})).filter(({p,id})=>id&&this.timeX(p[0])>=minX&&this.timeX(p[0])<=maxX&&126-(menuValue(meta,p[1])-bounds.min)/(bounds.max-bounds.min)*112>=minY&&126-(menuValue(meta,p[1])-bounds.min)/(bounds.max-bounds.min)*112<=maxY).map(p=>p.id));this.drawAutomation();return;}
   if(drag.type!=='point')return;const source=drag.original,dt=Math.max(-Math.min(...source.map(p=>p.time)),Math.min(this.span()-1-Math.max(...source.map(p=>p.time)),this.xTime(e,curve)-drag.start)),values=source.map(p=>menuValue(meta,p.value));let dv=(drag.y-e.clientY)/box.height*140/112*(bounds.max-bounds.min);if(bounds.discrete)dv=Math.round(dv);dv=Math.max(bounds.min-Math.min(...values),Math.min(bounds.max-Math.max(...values),dv));
   for(const p of source){const i=this.performance.pointIds[this.curve].indexOf(p.id);if(i>=0)c.points[i]=[Math.round(p.time+dt),storageValue(meta,menuValue(meta,p.value)+dv)];}this.cursorMs=c.points[this.pointIndex()][0];this.drawAutomation();
  };
  curve.onpointerup=e=>{const drag=this.drag;if(!drag||drag.pointer!==e.pointerId)return;this.drag=null;if(drag.type!=='point')return;const changes=this.pointSelection();const changed=changes.some(p=>{const old=drag.original.find(x=>x.id===p.id);return !old||old.time!==p.time||old.value!==p.value;});if(!changed)return;
   const c=this.currentCurve();for(const p of drag.original){const i=this.performance.pointIds[this.curve].indexOf(p.id);if(i>=0)c.points[i]=[p.time,p.value];}this.applyPoints(0,changes);
  };
  curve.onpointercancel=()=>{if(this.drag?.original){const c=this.currentCurve();for(const p of this.drag.original){const i=this.performance.pointIds[this.curve].indexOf(p.id);if(i>=0)c.points[i]=[p.time,p.value];}}this.drag=null;this.drawAutomation();};

 }
 setCursor(time){if(!Number.isFinite(time)||this.recording)return;this.cursorMs=Math.max(0,Math.min(this.span()-1,this.snap(time)));this.gesture++;this.setCursorWriting(true);this.followControl();this.drawCurveOptions();this.drawAutomation();this.api.refreshValues?.();}
 setCursorWriting(on){this.cursorWriting=!!on&&!this.recording;if(this.cursorWriting&&this.api.hasStep())this.api.laneDefaults?.();this.$('cursor-write').checked=this.cursorWriting;this.paintCursor();this.api.refreshValues?.();}
 paintCursor(){const x=this.timeX(this.cursorMs);for(const line of[this.noteCursor,this.curveCursor])if(line){line.setAttribute('x1',x);line.setAttribute('x2',x);}if(this.rulerCursor)this.rulerCursor.setAttribute('d',`M${x-5},0L${x+5},0L${x+5},6L${x},11L${x-5},6Z M${x},10V28`);const input=this.$('clip-cursor');if(document.activeElement!==input)input.value=this.toDisplay(this.cursorMs);input.max=this.toDisplay(this.span()-1);const sticky=document.getElementById('automation-cursor');if(sticky&&document.activeElement!==sticky)sticky.value=this.toDisplay(this.cursorMs);const ruler=this.$('clip-ruler');ruler.setAttribute('aria-valuemax',this.span()-1);ruler.setAttribute('aria-valuenow',this.cursorMs);ruler.setAttribute('aria-valuetext',this.toDisplay(this.cursorMs)+' '+this.unit());
  const label=this.selectedControl?this.controlLabel(this.selectedControl.p):this.currentCurve()?curveLabel(this.currentCurve().target,this.performance||{}):'Select a menu control';this.$('cursor-control').textContent=label;const dockLabel=document.getElementById('dock-selection');if(dockLabel)dockLabel.textContent=this.cursorWriting?'Points at cursor':this.api.hasStep()?'Trig locks':'Live controls';const bar=document.getElementById('automation-toolbar');if(bar){bar.hidden=!this.cursorWriting;bar.querySelector('strong').textContent='POINTS · '+label+' · @ '+this.toDisplay(this.cursorMs)+' '+this.unit();}
 }
 binding(p){
  if(p?.key==='tempo_bpm')return {type:'timing',index:0,owner:0,take:0};
  return p&&this.bindings.get(p.id);
 }
 controlLabel(p){const target=this.binding(p);return target?curveLabel({...target,take:0},this.performance||{}).replace(/ · Take 1$/,''):p?.name||'Control';}
 selectControl(p,spec=null){if(!p||this.api.hasStep())return;this.selectedControl={p,spec};this.clearPoints();this.followControl();this.drawCurveOptions();this.drawAutomation();for(const c of document.querySelectorAll('.control'))c.classList.toggle('automation-selected',!!c.querySelector('[data-parameter="'+p.key+'"]'));}
 followControl(){if(!this.selectedControl)return;const target=this.binding(this.selectedControl.p);if(!target){this.virtualCurve=null;return;}const found=activeCurve(this.performance?.automation||[],target,this.cursorMs,this.span());if(found){this.curve=found.index;this.virtualCurve=null;}else this.virtualCurve={target,points:[]};}
 valueAtControl(p){if(!this.cursorWriting||this.api.hasStep()||!this.performance)return null;const target=this.binding(p);if(!target)return null;const found=activeCurve(this.performance.automation,target,this.cursorMs,this.span());return found?curveValue(found.c,this.cursorMs,this.span(),this.performance):null;}
 beginControl(p,spec){this.gesture++;this.selectControl(p,spec);}
 writeControl(p,value){if(!this.cursorWriting||this.recording||this.api.hasStep())return false;const target=this.binding(p);if(!target||!this.performance){this.api.message('This setting has no editable automation curve.',true);return true;}if(this.selectedControl?.p.id!==p.id)this.beginControl(p);const frame=this.frame(),token=(frame.settings[frame.focus].voice_engine_mode?16:0)+(frame.settings[frame.focus].voice_engine_edit??1),gesture=Math.max(1,this.gesture),time=Math.round(this.cursorMs);
  this.send('at',[frame.focus,p.id,time,value,frame.patches[frame.focus],token,gesture,((TYPES.indexOf(target.type)<<24)|((target.owner??255)<<16)|(target.index??0))>>>0],'at:'+routeKey(target)+':'+time);const found=activeCurve(this.performance.automation,target,time,this.span());let curve=found?.c;if(!curve){curve={target:{...target},points:time>0?[[0,storageValue(p,this.api.liveValue?.(p.key)??p.initial)]]:[]};this.performance.automation.push(curve);this.performance.pointIds.push(curve.points.map(()=>0));this.curve=this.performance.automation.length-1;this.virtualCurve=null;}const stored=storageValue(p,value),index=curve.points.findIndex(x=>x[0]===time);if(index>=0)curve.points[index][1]=stored;else{const at=curve.points.findIndex(p=>p[0]>time),insert=at<0?curve.points.length:at;curve.points.splice(insert,0,[time,stored]);this.performance.pointIds[found?.index??this.curve]?.splice(insert,0,0);}this.drawCurveOptions();this.drawAutomation();this.api.message('Point set · '+this.controlLabel(p)+' · '+this.toDisplay(time)+' '+this.unit());return true;
 }
 animate(now){const position=this.clipClock.position(this.frame()?.activeClip??-1,this.span(),now);for(const line of[this.playhead,this.curvePlayhead])if(line){line.setAttribute('visibility',position===null?'hidden':'visible');if(position!==null){const x=this.timeX(position);line.setAttribute('x1',x);line.setAttribute('x2',x);}}}
 wholePhrase(){this.$('phrase-start').value=0;this.$('phrase-end').value=this.toDisplay(this.span());this.drawTimeline();}
 drawKeyboard(){const target=this.$('browser-keys');target.replaceChildren();if(this.materialActive())return;const layout=this.pianoLayout();for(let i=0;i<12;++i){const note=Math.max(0,Math.min(127,(Number(this.$('key-octave').value)+1)*12+i)),button=el('button',noteName(note));if(!layout.allowed.has(note))continue;button.dataset.note=note;button.onpointerdown=e=>{e.preventDefault();button.setPointerCapture(e.pointerId);button.dataset.owner=this.frame().focus;this.send('key',[Number(button.dataset.owner),note,100,1],'key:'+note);button.classList.add('held');};button.onpointerup=button.onpointercancel=()=>{this.send('key',[Number(button.dataset.owner??this.frame().focus),note,100,0],'key:'+note);button.classList.remove('held');};target.append(button);}}
 releaseTouches(){if(this.activeTouches.size)this.api.keysOff?.(false);this.activeTouches.clear();}
 releaseKeys(){this.activeTouches.clear();this.api.keysOff?.(true);this.api.materialRelease?.();for(const b of this.root.querySelectorAll('#browser-keys button'))b.classList.remove('held');}
 canCapture(p){
  return p&&!p.action&&(p.lock>=0||this.binding(p)||
    /^layers_(?:fx[0-9]+|glide|depth|z_mode|z|return)$/.test(p.key)||
    /^(table|scanned|fm|noise|reson|partials|lowform|bore|seq_recipe)_/.test(p.key)||
    ['seq_length','seq_rate','seq_rotation','seq_active','seq_mute','seq_velocity','seq_gate',
      'seq_scale','seq_duration_mode','seq_time_ms','seq_direction','seq_path'].includes(p.key));
 }
 armPart(p){return p.key==='tempo_bpm'?0:(this.frame()?.focus??0);}
 drawArms(){
  this.$('clip-arm-count').textContent=this.allArmed?'Touch capture · continuous controls; choices hold':`${this.arms.size} parameter arms · touch overdub`;
  const editingTrig=this.api.hasStep();
  for(const button of document.querySelectorAll('[data-automation-arm]')){
   const {parameter,show}=this.armControls.get(button);
   button.hidden=show.hidden=editingTrig||!this.canCapture(parameter);
   const route=this.armPart(parameter)+':'+parameter.id;
   button.setAttribute('aria-pressed',String(this.allArmed||this.arms.has(route)));
  }
 }
 armControl(p,container){
  if(!p||p.action)return;
  const button=el('button','●'),show=el('button','↗');
  button.type=show.type='button';
  button.className='automation-arm';
  button.dataset.automationArm=p.id;
  button.title='Arm '+p.name+' for parameter recording';
  button.setAttribute('aria-label',button.title);
  button.onclick=()=>{
   const part=this.armPart(p),route=part+':'+p.id,on=!this.arms.has(route);
   this.allArmed=false;
   this.$('clip-arm-all').checked=false;
   this.send('armall',[part,0]);
   if(on)this.arms.add(route);else this.arms.delete(route);
   this.send('arm',[part,p.id,on?1:0],'arm:'+route);
   this.drawArms();
  };
  show.className='automation-show';
  show.title='Show recorded '+p.name;
  show.setAttribute('aria-label',show.title);
  show.onclick=()=>{
   this.selectControl(p);
   this.$('clip-automation').scrollIntoView({block:'center',behavior:'smooth'});
  };
  button.hidden=show.hidden=true;
  this.armControls.set(button,{parameter:p,show});
  container.append(button,show);
 }
 touch(p,on){
  if(!this.recording||this.api.hasStep()||!this.canCapture(p))return;
  const part=this.frame().focus,route=part+':'+p.id;
  if(on)this.activeTouches.set(route,{part,id:p.id});else this.activeTouches.delete(route);
  this.send('touch',[part,p.id,on?1:0],'touch:'+p.id);
 }
 async operation(fn){if(this.busy)return;this.busy=true;this.api.exclusive?.(true);this.$('pack-status').textContent='Working…';try{await fn();}catch(e){this.$('pack-status').textContent=e.message;this.api.message(e.message,true);}finally{this.busy=false;this.api.exclusive?.(false);}}
 download(bytes,name){const url=URL.createObjectURL(new Blob([bytes],{type:'application/octet-stream'})),a=el('a');a.href=url;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);}
 async exportCollection(){await this.operation(async()=>{const slots=this.exportSlots.size?[...this.exportSlots]:[this.frame().activeClip],c=this.api.connection();if(this.api.pending()||this.recording)throw Error('Finish recording and pending edits before export.');const result=await c.command('read',slots.length===1?String(slots[0]):'all'),read=await openPack(new Uint8Array(await(await c.file(result.result)).arrayBuffer()));c.rememberAssets(read.doc,true);const selected=selectComposition(read.doc,slots.map(i=>'clip-'+(i+1)),this.$('pack-chains').checked),bytes=await buildPack(selected,read.files,{portable:this.$('pack-audio').checked,omitAssets:new Set(selected.assets.map(a=>a.sha256)),fetchAsset:async a=>{const source=read.doc.assets.find(x=>x.id===a.id),url=source?.url;if(!url)throw Error('Audio link unavailable for '+a.name);const response=await fetch(url,{credentials:'same-origin',cache:'no-store'});if(!response.ok)throw Error('Audio download failed for '+a.name);return new Uint8Array(await response.arrayBuffer());}});this.download(bytes,'s3g-thru-clips.thrupack');this.$('pack-status').textContent=`Exported ${selected.clips.length} clips${this.$('pack-audio').checked?' with WAVs':' with audio references'}.`;});}
 async openCollection(file){if(!file)return;await this.operation(async()=>{if(file.size>2*1024*1024*1024)throw Error('Collection exceeds 2 GiB.');this.collection=file.name.endsWith('.json')?{doc:validateComposition(parseCompositionJSON(await file.text())),files:new Map(),portable:false}:await openPack(new Uint8Array(await file.arrayBuffer()));this.selectedFiles=new Set(this.collection.doc.clips.map(c=>c.id));this.drawCollection();});}
 drawCollection(){const pack=this.collection,root=this.$('pack-clips');root.replaceChildren();if(!pack)return;const occupied=this.frame()?.occupied||Array(64).fill(false),used=new Set;for(const c of pack.doc.clips){const row=el('div');row.className='pack-row';const check=el('input');check.type='checkbox';check.dataset.offline='true';check.checked=this.selectedFiles.has(c.id);check.onchange=()=>check.checked?this.selectedFiles.add(c.id):this.selectedFiles.delete(c.id);const label=el('span',c.name||c.id),mode=el('small',c.mode),select=el('select');select.dataset.packClip=c.id;select.dataset.offline='true';for(let i=0;i<64;++i){const o=el('option',`${i+1}${occupied[i]?' · occupied':' · empty'}`);o.value=i;select.append(o);}const slot=occupied.findIndex((busy,i)=>!busy&&!used.has(i));select.value=slot<0?'0':String(slot);used.add(Number(select.value));row.append(check,label,mode,select);root.append(row);}
 const assets=this.$('pack-assets');assets.replaceChildren();for(const a of pack.doc.assets){const present=pack.files.has(a.file),line=el('p',`${present?'✓':'○'} ${a.name} ${present?'included':'needs WAV or matching audio on Move'}`);assets.append(line);}this.$('pack-status').textContent=`${pack.doc.clips.length} clips · ${pack.doc.assets.length} assets · ${(pack.doc.chains||[]).length} chains. Choose destination slots; Move is unchanged.`;}
 async linkWavs(files){if(!this.collection)return;await this.operation(async()=>{for(const file of files){const bytes=new Uint8Array(await file.arrayBuffer()),hash=sha256(bytes),asset=this.collection.doc.assets.find(a=>a.sha256===hash);if(!asset)throw Error('No matching asset hash for '+file.name);this.collection.files.set(asset.file,bytes);}this.drawCollection();});}
 async saveCollection(){if(!this.collection)return;await this.operation(async()=>{const doc=selectComposition(this.collection.doc,[...this.selectedFiles],this.$('pack-chains').checked),bytes=await buildPack(doc,this.collection.files,{portable:this.$('pack-audio').checked,omitAssets:new Set(doc.assets.map(a=>a.sha256))});this.download(bytes,(doc.title||'s3g-thru-clips').replace(/[^A-Za-z0-9_-]/g,'-')+'.thrupack');this.$('pack-status').textContent='Collection saved.';});}
 async importCollection(){if(!this.collection||!this.api.linked())return;const mapping=[...this.root.querySelectorAll('[data-pack-clip]')].filter(s=>this.selectedFiles.has(s.dataset.packClip)).map(s=>({clip:s.dataset.packClip,slot:Number(s.value)}));if(!mapping.length)return;const replace=mapping.some(m=>this.frame().occupied[m.slot]);if(new Set(mapping.map(m=>m.slot)).size!==mapping.length)return this.api.message('Each imported clip needs a different destination.',true);
  if(!await this.confirm(`Import ${mapping.length} clips${replace?' and replace occupied destinations':''}? Playback stops while samples load, then the first imported clip becomes active.${this.$('pack-chains').checked?' The imported chains replace the project chain banks.':''}`))return;
  await this.operation(async()=>{if(this.recording||this.api.pending())throw Error('Finish recording and pending edits before import.');const c=this.api.connection(),doc=selectComposition(this.collection.doc,mapping.map(m=>m.clip),this.$('pack-chains').checked),bytes=await buildPack(doc,this.collection.files,{portable:false,omitAssets:new Set([...c.cachedAssets].filter(hash=>!doc.assets.some(a=>a.sha256===hash&&this.collection.files.has(a.file))))}),pack=await c.upload(new Blob([bytes]),'.thrupack'),request=await c.upload(new Blob([JSON.stringify({pack,mapping,selected:0,replace,chains:this.$('pack-chains').checked})],{type:'application/json'}),'.json');await c.command('apply',request);this.$('pack-status').textContent='Collection imported. Undo import restores the previous destinations.';this.api.relink();this.version='';});
 }
}
