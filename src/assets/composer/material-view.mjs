// Wire pad IDs follow the Move hardware. Show them from the top left.
export const materialCellIndex = pad => (3-Math.floor(pad/8))*8+pad%8;
export const materialPadOrder = Array.from({length:32},(_,i)=>materialCellIndex(i));
export const materialPadLabel = pad => 'P'+String(materialCellIndex(pad)+1).padStart(2,'0');
export const isMaterialEvent = note => Number.isInteger(note?.materialLane)&&note.materialLane>=1
    &&note.materialLane<=4&&Number.isInteger(note.pad)&&note.pad>=0&&note.pad<32;

export function materialPadLayout(map) {
    const allowed = new Set(materialPadOrder.filter(pad=>map?.cells?.[materialCellIndex(pad)]));
    return {rows:materialPadOrder,allowed,height:32*14,
        y:pad=>materialCellIndex(pad)*14,
        at:y=>materialPadOrder[Math.max(0,Math.min(31,Math.floor(y/14)))]};
}
export function materialNotePayload(note,id,deleted,token) {
    return [0,id,Math.round(note.timeMs),Math.max(1,Math.round(note.durationMs)),
        note.velocity,note.pad,deleted?1:0,note.materialLane,token||0];
}
export function validateMaterialMaps(maps) {
    return Array.isArray(maps)&&maps.length===4&&maps.every(map=>
        Number.isInteger(map?.token)&&map.token>=0&&map.token<=2147483647
        &&Number.isInteger(map.filled)&&map.filled>=0&&map.filled<=0xffffffff
        &&Array.isArray(map.cells)&&map.cells.length===32&&map.cells.every((cell,i)=>cell===null
            ? !((map.filled>>>i)&1)
            : map.token>0&&Array.isArray(cell)&&cell.length===3&&cell.every(Number.isFinite)
                &&cell[0]>=0&&cell[1]<=1&&cell[1]>cell[0]&&Number.isInteger(cell[2])&&Math.abs(cell[2])<=12));
}

export class MaterialView {
    constructor(root,api) {
        this.root=root;this.api=api;this.held=new Map();this.selected=-1;
        root.className='material-view';root.hidden=true;
        root.innerHTML='<header><strong>MATERIAL</strong><div class="material-lanes" role="group" aria-label="Material source lane"></div></header><div class="material-grid" role="group" aria-label="Material pads"></div><p id="material-pad-status">Choose a lane</p>';
        const lanes=root.querySelector('.material-lanes'),grid=root.querySelector('.material-grid');
        this.status=root.querySelector('#material-pad-status');
        this.lanes=Array.from({length:4},(_,lane)=>{
            const button=document.createElement('button');button.type='button';
            button.textContent=lane+1;button.setAttribute('aria-label','Lane '+(lane+1));
            button.onclick=()=>{if(this.data?.enabled&&lane!==this.data.lane){this.release();this.api.lane(lane);}};
            lanes.append(button);return button;
        });
        this.pads=materialPadOrder.map((pad,index)=>{
            const button=document.createElement('button');button.type='button';button.dataset.pad=pad;button.dataset.row=Math.floor(index/8);
            button.textContent=String(index+1).padStart(2,'0');button.setAttribute('aria-label',materialPadLabel(pad));
            button.onpointerdown=e=>{if(e.button!==0||button.disabled)return;e.preventDefault();button.focus({preventScroll:true});button.setPointerCapture(e.pointerId);this.press(pad);};
            button.onpointerup=button.onpointercancel=button.onlostpointercapture=()=>this.releasePad(pad);
            let keyboard=false;
            button.onkeydown=e=>{if(e.key!==' '&&e.key!=='Enter')return;e.preventDefault();if(!e.repeat){keyboard=true;this.press(pad);}};
            const endKey=()=>{if(keyboard){keyboard=false;this.releasePad(pad);}};
            button.onkeyup=e=>{if(e.key!==' '&&e.key!=='Enter')return;e.preventDefault();endKey();};
            button.onblur=endKey;
            grid.append(button);return button;
        });
        window.addEventListener('blur',()=>this.release());
    }
    update(data) {
        if(this.data?.stamp!==data.stamp){
            // Move releases gates when changing lanes/algorithms. End any
            // remaining browser gate before painting a different map.
            this.release();
            if(this.data?.lane!==data.lane||this.data?.clip!==data.clip)this.selected=-1;
        }
        const previous=this.data;
        this.data=data;
        if(previous?.stamp!==data.stamp||previous?.active!==data.active||previous?.enabled!==data.enabled
            ||previous?.playing!==data.playing)this.paint();
    }
    select(pad) {
        if(pad===this.selected)return;
        this.selected=pad;this.paint();
    }
    window() {
        const map=this.data?.map;
        if(!this.data?.active||!map||this.selected<0)return null;
        const cell=map.cells[materialCellIndex(this.selected)];
        return cell?{low:cell[0],high:cell[1],pitch:cell[2],label:materialPadLabel(this.selected)}:null;
    }
    press(pad) {
        const data=this.data;
        const cell=data?.map?.cells?.[materialCellIndex(pad)];
        if(!data?.enabled||!cell||this.held.has(pad))return;
        this.held.set(pad,data);this.select(pad);this.api.select(pad);
        this.api.pad(data.lane,pad,true,data.map.token);
    }
    releasePad(pad) {
        const data=this.held.get(pad);if(!data)return;
        this.held.delete(pad);this.api.pad(data.lane,pad,false,data.map.token);this.paint();
    }
    release() {for(const pad of this.held.keys())this.releasePad(pad);}
    cancel() {this.held.clear();this.paint();}
    paint() {
        const data=this.data;
        this.root.hidden=!data?.active;if(!data?.active)return;
        for(const [lane,button] of this.lanes.entries()){
            button.setAttribute('aria-pressed',String(lane===data.lane));
            button.dataset.unavailable=String(!data.enabled);button.disabled=!data.enabled;
        }
        for(const [index,button] of this.pads.entries()){
            const pad=materialPadOrder[index],cell=data.map?.cells?.[index];
            const filled=Boolean((data.map?.filled>>>index)&1);
            button.classList.toggle('filled',filled);
            button.classList.toggle('empty',!cell);
            button.classList.toggle('held',this.held.has(pad));
            button.classList.toggle('playing',Boolean((data.playing>>>pad)&1));
            button.classList.toggle('selected',this.selected===pad);
            button.dataset.unavailable=String(!data.enabled||!cell);button.disabled=!data.enabled||!cell;
            const pitch=cell?.[2];
            const title=materialPadLabel(pad)+(cell?pitch?' · '+(pitch>0?'+':'')+pitch+' st':'':' · empty');
            if(button.title!==title){button.title=title;button.setAttribute('aria-label',title);}
        }
        const region=this.window();
        const text=region?region.label+(region.pitch?' · '+(region.pitch>0?'+':'')+region.pitch+' st':'')
            :data.map?.cells?.some(Boolean)?'Press to play · double-click a roll row to add'
            :'No mapped pads on this lane';
        if(this.status.textContent!==text)this.status.textContent=text;
    }
}
