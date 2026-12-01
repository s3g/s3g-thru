const node=(tag,text,cls)=>{const e=document.createElement(tag);if(text!==undefined)e.textContent=text;if(cls)e.className=cls;return e;};
const scans={projects:'list',recover:'recover_list',trash:'trash_list',archives:'scan',history:'history_page'};
export function validProjectName(name){return typeof name==='string'&&/^[A-Za-z0-9 _-]{1,40}$/.test(name)&&name.trim().length>0;}
export function projectSelection(data,entry){if(!data||!entry)throw Error('Select a project first.');return {project:data.project,revision:data.revision,index:entry.index,entry:entry.name};}
export function validateProjects(data){
 if(data?.v!==1||!/^\d+$/.test(data.project)||!/^\d+$/.test(data.owner)||!/^\d+$/.test(data.revision)||typeof data.name!=='string'||!Number.isInteger(data.job)||!Array.isArray(data.entries)||data.entries.length>32||data.entries.some((e,i)=>e.index!==i||typeof e.name!=='string'||typeof e.id!=='string'))throw Error('Invalid Projects response. Reconnect and retry.');return data;
}
export class ProjectsView {
 constructor(api){
  this.api=api;this.tab='projects';this.selected=null;this.version='';this.generation=0;this.busy=false;this.loading=false;this.operation=null;this.lastExport='';
  const d=this.dialog=node('dialog',undefined,'projects-workspace');d.id='projects-workspace';d.setAttribute('aria-labelledby','projects-title');
  d.innerHTML=`<header><h2 id="projects-title">Projects</h2><button id="pj-close" type="button">Return to live panel</button></header>
   <p class="project-active">ACTIVE <strong id="pj-active">Reading…</strong><span id="pj-protection"></span></p>
   <section class="project-name-tools"><label>NAME <input id="pj-name" maxlength="40" autocomplete="off" aria-label="Project name"></label><button id="pj-new" type="button">New</button><button id="pj-save-as" type="button">Save As</button><button id="pj-rename" type="button">Rename active</button></section>
   <nav class="project-tabs" aria-label="Project lists"><button id="pj-tab-projects" type="button">Open</button><button id="pj-tab-recover" type="button">Recover</button><button id="pj-tab-trash" type="button">Trash</button><button id="pj-tab-archives" type="button">.thru backups</button></nav>
   <div class="project-list-tools"><button id="pj-back" type="button" hidden>Back to projects</button><span id="pj-context">Saved projects</span><button id="pj-refresh" type="button">Refresh</button></div>
   <div id="pj-list" class="project-list" role="list" aria-label="Saved projects"></div>
   <div class="project-list-tools"><button id="pj-previous" type="button">Previous page</button><output id="pj-page"></output><button id="pj-next" type="button">Next page</button></div>
   <section class="project-selection"><strong id="pj-selected">Select a project</strong><span id="pj-size"></span><div class="project-actions"><button id="pj-open" type="button">Open project</button><button id="pj-history" type="button">Recovery versions</button><button id="pj-trash" type="button">Move to Trash</button><button id="pj-restore" type="button">Restore to Open</button><button id="pj-purge" type="button" class="danger">Delete Forever</button><button id="pj-recover" type="button">Recover version</button><button id="pj-import" type="button">Import backup</button></div></section>
   <section class="project-backups"><h3>Portable .thru backups</h3><p>Export the complete active project with its samples, or upload a backup. Import creates a BeforeImport backup and requires reopening Thru.</p><div class="project-actions"><button id="pj-export" type="button">Export active project</button><a id="pj-download" hidden download>Download last export</a><label class="file-button">Upload &amp; import .thru <input id="pj-upload" type="file" accept=".thru"></label></div></section>
   <div class="project-progress"><progress id="pj-progress" max="1" hidden></progress><p id="pj-message" role="status"></p><button id="pj-stop" type="button">Stop playback</button></div>`;
  document.body.append(d);this.$=id=>d.querySelector('#pj-'+id);
  this.$('close').onclick=()=>this.close();d.oncancel=e=>{e.preventDefault();this.close();};
  for(const tab of Object.keys(scans).filter(t=>t!=='history'))this.$('tab-'+tab).onclick=()=>this.browse(tab);
  this.$('name').oninput=()=>{this.nameEdited=true;this.enabled();};
  for(const [id,op]of [['new','new'],['save-as','save_as'],['rename','rename']])this.$(id).onclick=()=>this.named(op);
  this.$('refresh').onclick=()=>this.browse(this.tab,this.data?.page||0);
  this.$('previous').onclick=()=>this.browse(this.tab,Math.max(0,(this.data?.page||0)-1));this.$('next').onclick=()=>this.browse(this.tab,(this.data?.page||0)+1);
  this.$('back').onclick=()=>this.browse(this.historyOrigin||'recover');
  this.$('history').onclick=()=>this.history();
  for(const op of ['open','delete','restore','purge','recover','import'])this.$(op==='delete'?'trash':op).onclick=()=>this.selectedAction(op);
  this.$('export').onclick=()=>this.perform('export').catch(()=>{});this.$('stop').onclick=()=>this.perform('stop').catch(()=>{});
  this.$('upload').onchange=()=>this.importFile(this.$('upload').files?.[0]);
 }
 message(text,error=false){this.$('message').textContent=text;this.$('message').dataset.error=String(error);}
 context(){if(this.owner!==this.api.connection()||!this.owner?.connected)throw Error('Move disconnected. Reconnect and reopen Projects.');}
 async open(){
  if(this.dialog.open)return;if(!this.api.connection()?.connected||this.api.pending())return this.api.message('Connect to Move and finish pending edits before opening Projects.',true);
  this.owner=this.api.connection();this.generation++;this.data=null;this.version='';this.tab='projects';this.selected=null;this.operation=null;this.nameEdited=false;this.dialog.showModal();this.api.exclusive(true);this.message('Reading Projects…');
  try{await this.perform('status');await this.browse('projects');}catch(e){this.message(e.message,true);}
 }
 close(){if(this.busy||this.data?.job)return;this.dialog.close();this.generation++;this.api.exclusive(false);}
 async request(q){this.context();const token=this.generation,file=await this.owner.upload(new Blob([JSON.stringify({...(q.op==='status'?{}:{project:this.data.project}),...q})],{type:'application/json'}),'.json');this.context();if(token!==this.generation)throw Error('Projects closed before the request was sent.');return this.owner.command('projects',file);}
 async perform(op,extra={}){
  if(this.busy)return;this.busy=true;this.enabled();this.message('Working…');
  try{const reply=await this.request({op,...extra});this.operation={op};await this.read(reply.result);if(['status','rename','stop'].includes(op)){this.operation=null;this.message(op==='rename'?'Project renamed.':op==='stop'?'Playback stopped.':this.data?.blocked?'Saved files protected. Choose Open, Recover or New.':'Choose a project or action.');}return reply;}
  catch(e){this.operation=null;this.message(e.message,true);throw e;}
  finally{this.busy=false;this.enabled();}
 }
 async read(path){
  if(!path)return;const mine=this.generation,data=validateProjects(await(await this.owner.file(path)).json());if(mine!==this.generation||!this.dialog.open)return;
  const previous=this.data;this.data=data;
  if(previous&&previous.project!==data.project){this.selected=null;this.nameEdited=false;this.api.relink();}
  if(this.selected)this.selected=data.entries.find(e=>e.id===this.selected.id&&e.name===this.selected.name)||null;
  this.draw();
  if(this.operation&&data.job===0){const {op}=this.operation;this.operation=null;
   if(!['status','rename','stop'].includes(op)){
    this.message(data.message||'Project operation complete.',!data.ok);
    if(data.ok&&op==='export'&&data.output){this.lastExport=data.output;this.downloadLink();}
    if(data.ok&&['open','new','save_as','recover'].includes(op))this.api.relink();
    if(data.ok&&['delete','restore','purge','open','new','save_as','recover'].includes(op))setTimeout(()=>{if(this.dialog.open&&!this.busy&&!this.data.job)this.browse(this.tab==='history'?'projects':this.tab);},0);
   }
  }
 }
 status(s){
  if(!this.dialog.open)return;if(!this.owner?.connected){this.message('Move disconnected. Reconnect and reopen Projects.',true);return;}
  if(!s.projects?.path||s.projects.version===this.version||this.busy||this.loading)return;
  this.version=s.projects.version;this.loading=true;this.read(s.projects.path).catch(e=>this.message(e.message,true)).finally(()=>{this.loading=false;});
 }
 async browse(tab,page=0){
  if(this.busy||this.data?.job)return;
  this.tab=tab;this.selected=null;
  try{await this.perform(scans[tab],{page});}catch{}
 }
 async history(){
  if(!this.selected)return;const target=projectSelection(this.data,this.selected);this.historyOrigin=this.tab;this.tab='history';this.selected=null;
  try{await this.perform('history',target);}catch{}
 }
 async select(entry){this.selected=entry;this.draw();if(this.tab==='trash')try{await this.perform('trash_info',projectSelection(this.data,entry));}catch{} }
 async named(op){
  const name=this.$('name').value.trim();if(!validProjectName(name))return this.message('Use 1–40 letters, numbers, spaces, hyphens or underscores.',true);
  const target={project:this.data.project,name};
  if(op!=='rename'&&!await this.confirm(op==='new'?'Create a new project?':'Save a separate project copy?',name,'Playback stops. The current project stays on Move.',op==='new'?'Create project':'Save As'))return;
  try{await this.perform(op,target);}catch{}
 }
 async selectedAction(op){
  if(!this.selected)return;const target=projectSelection(this.data,this.selected),name=this.selected.name;
  const prompt={open:['Open project?','Playback stops; the current project is saved.','Open project'],delete:['Move to Trash?','Files and recovery versions stay on Move.','Move to Trash'],restore:['Restore to Open?','Returns the project to Open without switching.','Restore to Open'],purge:['Permanently delete project?','Removes this project and its recovery history. This cannot be undone. Stop playback and finish saving first.','Delete Forever'],recover:['Recover this version?','Opens a separate recovered project; the original stays stored.','Recover version'],import:['Import .thru backup?','Creates a BeforeImport backup. Reopen Thru after import.','Import backup']}[op];
  if(!await this.confirm(prompt[0],name,prompt[1],prompt[2],op==='purge'))return;
  try{await this.perform(op,target);}catch{}
 }
 async importFile(file){
  if(!file)return;const project=this.data.project;
  if(!file.name.toLowerCase().endsWith('.thru'))return this.message('Choose a .thru project backup.',true);
  if(!await this.confirm('Upload and import backup?',file.name,'Creates a BeforeImport backup of the active project. Reopen Thru after importing.','Upload & import')){this.$('upload').value='';return;}
  this.busy=true;this.enabled();this.message('Uploading .thru backup…');
  try{this.context();const upload=await this.owner.upload(file,'.thru');this.busy=false;await this.perform('import',{project,upload,name:file.name.replace(/\.thru$/i,'.thru')});}
  catch(e){this.message(e.message,true);}finally{this.busy=false;this.$('upload').value='';this.enabled();}
 }
 confirm(title,name,description,label,danger=false){
  const d=node('dialog',undefined,'project-confirm');d.setAttribute('aria-label',title);
  d.append(node('h3',title),node('strong',name),node('p',description));const row=node('div',undefined,'project-actions'),cancel=node('button','Cancel'),ok=node('button',label,danger?'danger':'');cancel.type=ok.type='button';row.append(cancel,ok);d.append(row);document.body.append(d);
  return new Promise(resolve=>{const done=result=>{d.close();d.remove();resolve(result);};cancel.onclick=()=>done(false);ok.onclick=()=>done(true);d.oncancel=e=>{e.preventDefault();done(false);};d.showModal();cancel.focus();});
 }
 downloadLink(){const a=this.$('download');a.hidden=!this.lastExport;if(this.lastExport){a.href='/files/download?path='+encodeURIComponent(this.lastExport);a.download=this.lastExport.split('/').pop();a.textContent='Download '+a.download;}}
 draw(){
  const d=this.data;if(!d)return;
  this.$('active').textContent=d.name;this.$('protection').textContent=d.reopen?'Reopen Thru to finish import':d.blocked?'Recovery needed — files protected':d.snapshotError?'Snapshot save failed':'';
  if(!this.nameEdited&&document.activeElement!==this.$('name'))this.$('name').value=d.name;
  for(const tab of Object.keys(scans).filter(t=>t!=='history'))this.$('tab-'+tab).setAttribute('aria-pressed',String(tab===this.tab));
  this.$('back').hidden=this.tab!=='history';this.$('context').textContent=({projects:'Saved projects',recover:'Choose a project to recover',trash:'Trashed projects',archives:'Portable .thru backups',history:'Recovery versions · UTC'})[this.tab];
  this.$('list').replaceChildren();
  for(const e of d.entries){const button=node('button',e.name+(e.id===d.active&&this.tab!=='archives'&&this.tab!=='history'?' · active':''),'project-entry');button.type='button';button.setAttribute('role','listitem');button.setAttribute('aria-pressed',String(this.selected?.id===e.id&&this.selected?.name===e.name));button.onclick=()=>this.select(e);this.$('list').append(button);}
  if(!d.entries.length)this.$('list').append(node('p',d.job?'Reading…':this.tab==='trash'?'Trash is empty.':'No entries found.'));
  this.$('page').textContent=`Page ${d.page+1} / ${Math.max(1,Math.ceil(d.count/32))} · ${d.count} entries`;
  this.$('selected').textContent=this.selected?.name||'Select an entry';this.$('size').textContent=this.tab==='trash'&&this.selected?`Estimated storage freed: ${(d.trashBytes/1048576).toFixed(1)} MB` :'';
  const visible={open:this.tab==='projects',history:['projects','recover','trash'].includes(this.tab),trash:this.tab==='projects',restore:this.tab==='trash',purge:this.tab==='trash',recover:this.tab==='history',import:this.tab==='archives'};
  for(const[key,on]of Object.entries(visible))this.$(key).hidden=!on;
  this.$('progress').hidden=!d.job;if(d.total)this.$('progress').value=Math.max(0,Math.min(1,d.bytes/d.total));else this.$('progress').removeAttribute('value');
  if(d.job)this.message(d.action===14?'Deleting permanently…':d.job===5?'Opening project…':d.action===1?'Exporting project…':d.action===2?'Importing project…':'Working on Move…');
  if(d.reopen)this.message('Import complete. Reopen s3g Thru on Move, then reconnect this browser.');
  this.downloadLink();this.enabled();
 }
 enabled(){
  if(!this.dialog.open)return;
  const d=this.data,disabled=this.busy||!!d?.job||!this.owner?.connected||!!d?.reopen;
  for(const e of this.dialog.querySelectorAll('button,input'))e.disabled=disabled;
  this.$('close').disabled=this.busy||!!d?.job;
  for(const id of ['open','history','trash','restore','purge','recover','import'])this.$(id).disabled=disabled||!this.selected;
  this.$('trash').disabled=disabled||!this.selected||this.selected.id===d?.active;
  const named=validProjectName(this.$('name').value.trim());for(const id of ['new','save-as','rename'])this.$(id).disabled=disabled||!d||!named||(id!=='new'&&d.blocked);
  this.$('export').disabled=disabled||!d||d.blocked;
  this.$('previous').disabled=disabled||!d||d.page===0;this.$('next').disabled=disabled||!d||(d.page+1)*32>=d.count;
 }
}
