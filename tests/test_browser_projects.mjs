import assert from 'node:assert/strict';
import {validProjectName,projectSelection,validateProjects} from '../src/assets/composer/projects.mjs';
import {LiveEdits} from '../src/assets/composer/live.mjs';
import {newComposition} from '../src/assets/composer/format.mjs';
assert(validProjectName('Trial recovered'));assert(!validProjectName('../Trial'));assert(!validProjectName(' '.repeat(10)));assert(!validProjectName('x'.repeat(41)));
const data={v:1,project:'4',owner:'6',revision:'19',job:0,name:'Working',entries:[{index:0,id:'p-ab',name:'Trial'}]};assert.equal(validateProjects(data),data);assert.throws(()=>validateProjects({...data,entries:[{index:3,id:'p-ab',name:'Trial'}]}));assert.deepEqual(projectSelection(data,data.entries[0]),{project:'4',revision:'19',index:0,entry:'Trial'});
const writes=[],conn={client:'browser',connected:true,pending:false,send:(key,value)=>writes.push([key,value])};const live=new LiveEdits(conn);
live.reset(newComposition(),0,[0],[0],{project:'4',owner:'6'});live.push('p',[0,2,1.5]);live.flush();assert.equal(writes[0][0],'composer_edit_scoped');assert(writes[0][1].startsWith('4,6|browser|'));live.sendDirect('browser|2|gestureoff|0|0|1');assert.equal(writes[1][1],'4,6|browser|2|gestureoff|0|0|1');live.invalidate();live.flush();assert.equal(writes.length,2);live.close();
console.log('Browser Projects: names, response shape, frozen project/list selection, project-and-owner-scoped live edits and direct gesture release: PASS');
