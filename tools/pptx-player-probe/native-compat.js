import JSZip from "jszip";
const P="http://schemas.openxmlformats.org/presentationml/2006/main";
const A="http://schemas.openxmlformats.org/drawingml/2006/main";
const A16="http://schemas.microsoft.com/office/drawing/2014/main";
const P159="http://schemas.microsoft.com/office/powerpoint/2015/09/main";
const children=(el,ns,name)=>Array.from(el?.children??[]).filter(x=>x.namespaceURI===ns&&x.localName===name);
const child=(el,ns,name)=>children(el,ns,name)[0];
const descendants=(el,ns,name)=>Array.from(el?.getElementsByTagNameNS(ns,name)??[]);
const limit=8*1024*1024;
const yieldUI=()=>new Promise(resolve=>setTimeout(resolve,0));
function bounded(entry){
 return new Promise((resolve,reject)=>{
  const chunks=[];let size=0;
  const stream=entry.internalStream("uint8array");
  stream.on("data",chunk=>{size+=chunk.length;if(size>limit){stream.pause();reject(new Error("Slide XML exceeds limit"));return;}chunks.push(chunk);});
  stream.on("error",reject);stream.on("end",()=>{const out=new Uint8Array(size);let pos=0;for(const c of chunks){out.set(c,pos);pos+=c.length;}resolve(out);});stream.resume();
 });
}
// Only normalize an automatic main-sequence group whose two conditions
// explicitly mean "indefinite OR begin main sequence at zero".
function normalizeAutomatic(doc){
 let count=0;
 for(const main of descendants(doc,P,"cTn")){
  if(main.getAttribute("nodeType")!=="mainSeq"||child(main,P,"stCondLst"))continue;
  const id=main.getAttribute("id");if(!id)continue;
  for(const par of children(child(main,P,"childTnLst"),P,"par")){
   const group=child(par,P,"cTn"),list=child(group,P,"stCondLst");
   const cond=children(list,P,"cond");if(cond.length!==2||list.children.length!==2)continue;
   const indefinite=cond.find(c=>c.getAttribute("delay")==="indefinite"&&c.attributes.length===1&&!c.children.length);
   const begin=cond.find(c=>c.getAttribute("evt")==="onBegin"&&c.getAttribute("delay")==="0"&&c.attributes.length===2&&c.children.length===1&&child(c,P,"tn")?.getAttribute("val")===id);
   const effects=descendants(group,P,"cTn").filter(c=>c.hasAttribute("presetClass"));
   if(!indefinite||!begin||!effects.length||effects.some(c=>c.getAttribute("nodeType")!=="withEffect"||c.getAttribute("presetClass")!=="entr"))continue;
   indefinite.remove();begin.removeAttribute("evt");child(begin,P,"tn").remove();count++;
  }
 }
 return count;
}
function shapes(doc){
 const tree=descendants(doc,P,"spTree")[0],out=[];
 for(const el of Array.from(tree?.children??[])){
  if(el.namespaceURI!==P||!["sp","pic","cxnSp"].includes(el.localName))continue;
  const nv=Array.from(el.children).find(x=>x.namespaceURI===P&&x.localName.startsWith("nv"));
  const prop=child(nv,P,"cNvPr");if(!prop)continue;
  const ids=descendants(prop,A16,"creationId");
  const guid=ids.length===1?ids[0].getAttribute("id")?.replace(/[{}]/g,"").toLowerCase():"";
  if(!/^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/.test(guid))continue;
  const sp=child(el,P,"spPr");
  if(descendants(sp,A,"custGeom").length)continue;
  const geometry=descendants(sp,A,"prstGeom")[0]?.getAttribute("prst")??"";
  const text=descendants(el,A,"t").map(t=>t.textContent).join("\n");
  out.push({prop,guid,signature:JSON.stringify([el.localName,geometry,text]),name:prop.getAttribute("name")??""});
 }
 return out;
}
export async function prepareNativePlayback(file){
 if(file.size>128*1024*1024)throw new Error("PPTX exceeds compatibility limit");
 const started=performance.now();
 const zip=await JSZip.loadAsync(await file.arrayBuffer());
 const zipMs=Math.round(performance.now()-started);
 const entries=Object.values(zip.files).filter(e=>!e.dir&&/^ppt\/slides\/slide\d+\.xml$/.test(e.name));
 if(entries.length>1000)throw new Error("Too many slides");
 const docs=[],byId=new Map();let total=0,lastYield=performance.now();
 const stats={slides:entries.length,morphs:0,entrances:0,automaticGroups:0,identityNames:0,zipMs,scanMs:0,repackMs:0};
 const scanStart=performance.now();
 for(const entry of entries){
  const bytes=await bounded(entry);total+=bytes.length;if(total>64*1024*1024)throw new Error("Slide XML total exceeds limit");
  const doc=new DOMParser().parseFromString(new TextDecoder().decode(bytes),"application/xml");
  if(doc.documentElement.namespaceURI!==P||doc.documentElement.localName!=="sld"||doc.querySelector("parsererror"))throw new Error("Invalid slide XML");
  if(descendants(doc,P159,"morph").length)stats.morphs++;
  stats.entrances+=descendants(doc,P,"cTn").filter(c=>c.getAttribute("presetClass")==="entr").length;
  const automatic=normalizeAutomatic(doc);stats.automaticGroups+=automatic;
  const item={entry,doc,changed:automatic>0};docs.push(item);
  if(performance.now()-lastYield>=16){await yieldUI();lastYield=performance.now();}
 }
 // Decks without Morph need no identity index or object-name scanning.
 if(stats.morphs)for(const item of docs){
  const all=shapes(item.doc),counts=new Map();
  item.names=new Set(descendants(item.doc,P,"cNvPr").map(p=>p.getAttribute("name")));
  for(const s of all)counts.set(s.guid,(counts.get(s.guid)??0)+1);
  for(const s of all){
   const group=byId.get(s.guid)??[];group.push({...s,item,unique:counts.get(s.guid)===1});byId.set(s.guid,group);
  }
  if(performance.now()-lastYield>=16){await yieldUI();lastYield=performance.now();}
 }
 // Only unambiguous repeated identities of the same kind, preset geometry and
 // text. Never override explicit !! names or force changed-text/group morphs.
 for(const [guid,group] of byId){
  if(group.length<2||group.some(s=>!s.unique||s.name.startsWith("!!")||s.signature!==group[0].signature))continue;
  const name="!!DungMorph-"+guid;
  if(group.some(s=>s.item.names.has(name)))continue;
  for(const s of group){s.prop.setAttribute("name",name);s.item.changed=true;s.item.names.add(name);stats.identityNames++;}
 }
 stats.scanMs=Math.round(performance.now()-scanStart);
 if(!docs.some(d=>d.changed))return {file,stats};
 const repackStart=performance.now();
 for(const d of docs)if(d.changed)zip.file(d.entry.name,new XMLSerializer().serializeToString(d.doc));
 const blob=await zip.generateAsync({type:"blob",compression:"DEFLATE",compressionOptions:{level:1}});
 stats.repackMs=Math.round(performance.now()-repackStart);
 return {file:new File([blob],file.name,{type:file.type}),stats};
}
