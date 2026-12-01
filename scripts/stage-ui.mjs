import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {createHash} from 'node:crypto';
import {fileURLToPath, pathToFileURL} from 'node:url';

const sourceRoot=fileURLToPath(new URL('../src/',import.meta.url));
const digest=source=>createHash('sha256').update(source).digest('hex').slice(0,20);
const imports=/\bfrom\s+(['"])(\.{1,2}\/[^'"]+)\1/g;
const inside=(root,file)=>file.startsWith(root+path.sep);

// Schwung refreshes ui.js, but keeps imported modules cached across takeover
// launches. Give every local UI dependency an immutable, content-derived name.
// Include rewritten children in the hash so transitive changes refresh too.
export function runtimeUiFiles(root=sourceRoot){
 root=path.resolve(root);
 const files=new Map(),done=new Map(),visiting=new Set();
 function compile(file,entry=false){
  assert(inside(root,file),'UI dependency escapes source tree');
  if(done.has(file))return done.get(file);
  assert(!visiting.has(file),'Cyclic UI dependency: '+file);visiting.add(file);
  let text=fs.readFileSync(file,'utf8');
  text=text.replace(imports,(_,quote,specifier)=>{
   const target=compile(path.resolve(path.dirname(file),specifier));
   return 'from '+quote+(entry?'./'+target:'./'+path.posix.basename(target))+quote;
  });
  const name=entry?'ui.js':'assets/ui/'+path.basename(file,path.extname(file))+'.'+digest(text)+'.mjs';
  assert(!files.has(name)||files.get(name)===text,'UI asset name collision');
  files.set(name,text);done.set(file,name);visiting.delete(file);return name;
 }
 compile(path.join(root,'ui.js'),true);return files;
}

export function stageRuntimeUi(destination,root=sourceRoot){
 const files=runtimeUiFiles(root);
 for(const [name,text] of files){const file=path.join(destination,name);fs.mkdirSync(path.dirname(file),{recursive:true});fs.writeFileSync(file,text);}
 return files;
}

export function verifyRuntimeUi(destination){
 destination=path.resolve(destination);const visited=new Set();
 function check(name,entry=false){
  assert(entry||/^assets\/ui\/[\w.-]+\.[a-f0-9]{20}\.mjs$/.test(name),'Unversioned UI dependency: '+name);
  if(visited.has(name))return;visited.add(name);
  const file=path.resolve(destination,name);assert(inside(destination,file),'UI dependency escapes package');
  const text=fs.readFileSync(file,'utf8');
  if(!entry)assert(name.endsWith('.'+digest(text)+'.mjs'),'UI dependency content mismatch: '+name);
  for(const [, ,specifier] of text.matchAll(imports))check(path.posix.normalize(path.posix.join(path.posix.dirname(name),specifier)));
 }
 check('ui.js',true);assert(visited.size>1,'No UI dependencies checked');return visited.size-1;
}

if(process.argv[1]&&import.meta.url===pathToFileURL(path.resolve(process.argv[1])).href){
 const verify=process.argv[2]==='--verify',destination=process.argv[verify?3:2];
 assert(destination,'Usage: stage-ui.mjs [--verify] MODULE_DIRECTORY');
 if(!verify)stageRuntimeUi(destination);
 console.log('Immutable Move UI dependencies: '+verifyRuntimeUi(destination)+' verified');
}
