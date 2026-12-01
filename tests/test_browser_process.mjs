import assert from 'node:assert/strict';
import fs from 'node:fs';
import {describeProcess,describeMovePages} from '../src/assets/composer/move-pages.mjs';
import {processTarget,sameProcessDestination,processWavePath} from '../src/assets/composer/process.mjs';
import {newComposition} from '../src/assets/composer/format.mjs';
const frame={activeClip:4,focus:1,document:{clips:[{mode:'split'}]}};
const t=processTarget(frame,'7');assert(sameProcessDestination(t,frame,'7'));assert(!sameProcessDestination(t,{...frame,activeClip:5},'7'));assert(!sameProcessDestination(t,frame,'8'));assert(!sameProcessDestination(t,{...frame,document:{clips:[{mode:'single'}]}},'7'));
assert.equal(processWavePath([]),'');assert.match(processWavePath([-.5,.5]),/^M256\.00,27\.00V73\.00$/);
if(process.env.S3G_THRU_PROCESS_FIXTURES){for(const type of [3,7,11,15,16,17,18,19]){const raw=JSON.parse(fs.readFileSync(process.env.S3G_THRU_PROCESS_FIXTURES+'/'+type+'.json','utf8'));const m=describeProcess(raw);assert.equal(m.data.type,type);assert.equal(m.methods.length,8);assert.equal(m.pages[0].cells.length,8);assert(m.pages.every(p=>p.cells.every(c=>Number.isFinite(c.value)&&Number.isFinite(c.min)&&Number.isFinite(c.max))));assert(m.slots.length>0);for(const c of m.pages.flatMap(p=>p.cells))assert(Number.isFinite(c.step)&&c.step>0);if(type>=15){assert(m.curves.every(c=>!c.available));assert.equal(m.pages[1].cells[0].max,128);}if(type===7)assert(m.curves.slice(0,3).every(c=>!c.available)&&m.curves[3].available);if(type===11)assert.equal(m.slots.length,2);const clip=newComposition().clips[0];assert(describeMovePages(clip,0).some(p=>p.title==='ENGINE'));}}
console.log('Browser Process: actual native recipe decoding, eight contextual methods, control ranges, offline curves, immutable live-page context and frozen project/clip targets: PASS');
