// The same bounded ramp and inverse as include/thru_timing_warp.h.
export const WARP_CYCLES=[1,2,4,8,16,32,'lane-a','lane-b','lane-c','lane-d'];
export function warpReference(cycle){return cycle>=6&&cycle<WARP_CYCLES.length?cycle-6:-1;}
export function warpCycleBeats(cycle,period=0){
 return warpReference(cycle)>=0?(period>0?period:4):WARP_CYCLES[cycle]||4;
}
export function warpCycleLabel(cycle,beats){
 const lane=warpReference(cycle);
 return (lane>=0?'LANE '+'ABCD'[lane]+' · ':'')+Number(beats.toFixed(3))+' BEAT'+(beats===1?'':'S');
}
export const WARP_FIELDS=['type','from','to','div','shape','grid','pulses','mix'];
export function warpValues(settings={}){
 return [settings.warp_enabled||0,settings.warp_cycle??2,...Array.from({length:4},(_,p)=>WARP_FIELDS.map((f,i)=>settings['warp'+(p+1)+'_'+f]??[0,0,1,2,1.36,8,5,1][i])).flat()];
}
export function compileWarp(values=warpValues(),cycleBeats=0){
 const n=512,ramp=new Float32Array(n+1);let active=false;const beats=warpCycleBeats(values[1],cycleBeats);
 const sample=x=>{const at=Math.max(0,Math.min(1,x))*n,i=Math.min(n-1,Math.floor(at));return ramp[i]+(ramp[i+1]-ramp[i])*(at-i);};
 for(let i=0;i<=n;++i)ramp[i]=i/n;
 if(values[0]){
  for(let p=0;p<4;++p){const [type,from,to,div,shape,grid,pulses,mix]=values.slice(2+p*8,10+p*8);if(!type||!mix)continue;active=true;
   const low=sample(from),high=sample(to),span=to-from;
   for(let i=0;i<=n;++i){const x=i/n;if(x<=from||x>=to)continue;const local=(x-from)/span;let y;
    if(type===1){const v=local*div,k=Math.floor(v);y=(k+(v-k)**shape)/div;}
    else{const cell=local*grid,k=Math.floor(cell),a=Math.ceil(k*pulses/grid),b=Math.ceil((k+1)*pulses/grid);y=(a+(b-a)*(cell-k))/pulses;}
    ramp[i]=(1-mix)*ramp[i]+mix*(low+(high-low)*y);
   }
  }
  if(active)for(let i=0;i<=n;++i)ramp[i]=Math.fround(Math.fround(.9375*ramp[i])+Math.fround(.0625*Math.fround(i/n)));
 }
 const phase=x=>active?sample(x):x;
 const time=x=>{if(!active)return x;x=Math.max(0,Math.min(1,x));let a=0,b=n;while(b-a>1){const m=(a+b)>>1;if(ramp[m]<x)a=m;else b=m;}return(a+(x-ramp[a])/Math.max(1e-12,ramp[b]-ramp[a]))/n;};
 const map=(beat,inverse=false)=>{if(!active)return beat;const cycle=Math.floor(beat/beats),x=beat/beats-cycle;return(cycle+(inverse?phase(x):time(x)))*beats;};
 const clip=(t,duration,beatMs,inverse=false)=>{if(!active||!(duration>0)||!(beatMs>0))return t;const cycle=beats*beatMs,tail=cycle*Math.floor(duration/cycle);
  if(t>=tail&&duration>tail){const length=(duration-tail)/cycle,edge=time(length),x=(t-tail)/cycle;return tail+(inverse?phase(x*edge/length):time(x)*length/edge)*cycle;}
  return map(t/beatMs,inverse)*beatMs;
 };
 return {ramp,beats,active,phase,time,map,clip};
}
const NS='http://www.w3.org/2000/svg';
function mark(tag,attrs,text){const el=document.createElementNS(NS,tag);for(const[k,v]of Object.entries(attrs))el.setAttribute(k,v);if(text!==undefined)el.textContent=text;return el;}
// Product component: the ordinary page sliders remain the actual editors.
export class WarpView{
 constructor(){this.selected=0;this.key='';}
 mount(grid){
  if(this.element?.parentNode===grid)return;
  this.resize?.disconnect();const section=document.createElement('section');section.className='menu-page warp-overview';section.dataset.page='WARP VIEW';
  const head=document.createElement('header'),title=document.createElement('h3');title.textContent='WARPS';this.status=document.createElement('span');head.append(title,this.status);section.append(head);
  this.buttons=[];const tabs=document.createElement('div');tabs.className='warp-passes';
  for(let p=0;p<4;++p){const b=document.createElement('button');b.type='button';b.dataset.offline='true';b.textContent='Pass '+(p+1);b.onclick=()=>{this.selected=p;this.selectPanel();this.paint();};tabs.append(b);this.buttons.push(b);}section.append(tabs);
  this.svg=mark('svg',{role:'img','aria-label':'Timing ramp, straight reference and sequence event grid'});section.append(this.svg);
  const controls=document.createElement('div');controls.className='warp-control-pages';this.panels=[];
  for(const card of [...grid.children]){const pass=/^WARP ([1-4])$/.exec(card.dataset.page||'');if(pass){this.panels[Number(pass[1])-1]=card;card.classList.add('warp-pass-panel');controls.append(card);}}
  section.append(controls);grid.prepend(section);this.element=section;this.selectPanel();
  this.resize=new ResizeObserver(()=>this.paint());this.resize.observe(section);
 }
 selectPanel(){this.panels?.forEach((p,i)=>p.hidden=i!==this.selected);}
 update(settings,clip,events=[],cycleBeats=0){const values=warpValues(settings),key=[cycleBeats,...values].join(',');if(key!==this.key){this.key=key;this.map=compileWarp(values,cycleBeats);}this.values=values;this.clip=clip;this.events=events;this.paint();}
 paint(){if(!this.svg||!this.map||!this.values)return;const w=this.svg.clientWidth;if(w<1)return;const h=260,L=32,R=w-12,T=12,B=150,W=R-L,H=B-T,s=this.values.slice(2+this.selected*8,10+this.selected*8);
  this.status.textContent=(this.values[0]?'ON':'OFF')+' · '+warpCycleLabel(this.clip?.mode==='sequence'?this.values[1]:2,this.map.beats);this.buttons.forEach((b,p)=>b.setAttribute('aria-pressed',String(p===this.selected)));
  this.geometry={L,R,T,B};
  this.svg.setAttribute('viewBox',`0 0 ${w} ${h}`);this.svg.replaceChildren();
  const add=(tag,attrs,text)=>this.svg.append(mark(tag,attrs,text)),label=(x,y,text,anchor='start')=>add('text',{x,y,'text-anchor':anchor,fill:'currentColor'},text);
  add('rect',{x:L+s[1]*W,y:T,width:(s[2]-s[1])*W,height:H,fill:'currentColor',opacity:.045});
  for(const y of[0,.5,1]){add('line',{x1:L,x2:R,y1:B-y*H,y2:B-y*H,stroke:'currentColor',opacity:.13});label(L-7,B-y*H+3,String(y),'end');}
  let path='';for(let i=0;i<=128;++i)path+=(i?'L':'M')+(L+i/128*W).toFixed(2)+','+(B-this.map.phase(i/128)*H).toFixed(2);
  add('path',{d:path+`L${R},${B}H${L}Z`,fill:'currentColor',opacity:.05});add('line',{x1:L,x2:R,y1:B,y2:T,stroke:'currentColor','stroke-dasharray':'3 4',opacity:.4});add('path',{d:path,fill:'none',stroke:'currentColor','stroke-width':1.5});
  for(const x of[s[1],s[2]])add('line',{x1:L+x*W,x2:L+x*W,y1:T,y2:B,stroke:'currentColor',opacity:.25});
  for(const x of[0,.5,1])label(L+x*W,164,x===.5?'½':String(x),'middle');label((L+R)/2,180,'CYCLE TIME','middle');
  for(let p=0;p<4;++p){const y=194+p*17;label(7,y+8,'ABCD'[p]);add('line',{x1:L,x2:R,y1:y+10,y2:y+10,stroke:'currentColor',opacity:.13});const seen=new Set();for(const event of this.events[p]||[]){const x=Math.round(L+this.map.time(event)*W);if(seen.has(x))continue;seen.add(x);add('line',{x1:x,x2:x,y1:y,y2:y+10,stroke:'currentColor','stroke-width':1.5});}}
 }
 cursor(phase){if(!this.geometry||!this.svg)return;let line=this.svg.querySelector('[data-warp-cursor]');if(!Number.isFinite(phase)){line?.remove();return;}if(!line){line=mark('line',{'data-warp-cursor':'true',stroke:'currentColor','stroke-width':1,opacity:.55,'pointer-events':'none'});this.svg.append(line);}const {L,R,T,B}=this.geometry,x=L+((phase%1+1)%1)*(R-L);for(const[k,v]of Object.entries({x1:x,x2:x,y1:T,y2:255}))line.setAttribute(k,v);}
}
