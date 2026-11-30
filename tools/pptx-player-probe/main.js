import {createPptxViewer} from "pptx-vanilla-viewer";
import "pptx-vanilla-viewer/styles.css";
const fileInput=document.querySelector("#file"), status=document.querySelector("#status"), present=document.querySelector("#present");
let loaded=false, started=0, generation=0;
const host=document.querySelector("#host");
const fromStart=document.querySelector("#fromStart"),fullMotion=document.querySelector("#fullMotion");
const motionNotice=document.querySelector("#motionNotice"),effectCount=document.querySelector("#effectCount");
const reduced=matchMedia("(prefers-reduced-motion: reduce)");
const motionRules=new Map();
// Preserve OS accessibility preferences in editor chrome. On explicit opt-in,
// remove only the upstream blanket reduction from the presentation surface.
function syncMotionPolicy(){
  const walk=(rules,inReduced=false)=>{
    for(const rule of rules){
      const isReduced=inReduced||(rule instanceof CSSMediaRule&&rule.conditionText.includes("prefers-reduced-motion")&&rule.conditionText.includes("reduce"));
      if(isReduced&&rule instanceof CSSStyleRule){
        const selector=rule.selectorText;
        if(!motionRules.has(rule)&&selector.split(",").every(s=>/^\.pptxv\s+\*(?:::before|::after)?$/.test(s.trim()))&&
           rule.style.getPropertyValue("animation-duration")==="0.01ms"&&rule.style.getPropertyValue("transition-duration")==="0.01ms")
          motionRules.set(rule,selector);
      }
      if(rule.cssRules)walk(rule.cssRules,isReduced);
    }
  };
  for(const sheet of document.styleSheets){try{walk(sheet.cssRules);}catch{/* no access to foreign stylesheet */}}
  for(const [rule,original] of motionRules){
    rule.selectorText=fullMotion.checked?original.replace(/\.pptxv\b/g,".pptxv:not(.pptxv-presenting)"):original;
  }
  motionNotice.textContent=reduced.matches&&!fullMotion.checked
    ?"Hệ điều hành đang giảm chuyển động. Bật phát đầy đủ nếu muốn xem hiệu ứng gốc."
    :"";
}
fullMotion.checked=!reduced.matches;
fullMotion.addEventListener("change",syncMotionPolicy);
reduced.addEventListener("change",syncMotionPolicy);
function effectSummary(){
  const slides=viewer.getSlides();
  const transitions=slides.filter(s=>s.transition&& !["none","cut"].includes(s.transition.type));
  const morphs=transitions.filter(s=>s.transition.type==="morph").length;
  const native=slides.reduce((n,s)=>n+(s.nativeAnimations?.length??0),0);
  return {slides:slides.length,transitions:transitions.length,morphs,nativeAnimations:native};
}
function updateEffectCount(){
  const s=effectSummary();
  effectCount.textContent=`Player đọc: ${s.transitions} Transition · ${s.morphs} Morph · ${s.nativeAnimations} mục Animation gốc (chưa xác nhận phát đúng)`;
}

const setStatus=(message,error=false)=>{status.textContent=message;status.dataset.error=String(error);};
const viewer=createPptxViewer(host,{
  editable:false, readOnly:true, autosave:false, googleFonts:false, allowExternalContent:false,
  showToolbar:true, showThumbnails:true,
  onSlideChange:(index)=>{host.dataset.currentSlide=String(index);},
  onLoad:({slideCount})=>{host.dataset.slideCount=String(slideCount);loaded=true;present.disabled=false;fromStart.disabled=false;queueMicrotask(updateEffectCount);setStatus(`Đã đọc ${slideCount} slide · ${Math.round(performance.now()-started)} ms. Chưa nghiệm thu Morph.`);},
  onError:(message)=>{loaded=false;present.disabled=true;fromStart.disabled=true;setStatus(String(message),true);}
});
async function openFile(file,initialSlide=0){
  if(!file)return;
  const request=++generation;loaded=false;present.disabled=true;fromStart.disabled=true;effectCount.textContent="";fileInput.disabled=true;started=performance.now();
  host.dataset.slideCount="0";
  setStatus("Đang đọc PPTX từ bộ nhớ cục bộ…");
  try{await viewer.loadFile(file);if(loaded&&initialSlide>0)viewer.goToSlide(Math.min(initialSlide,viewer.getSlideCount()-1));}catch(err){if(request===generation)setStatus(String(err),true);}
  finally{if(request===generation)fileInput.disabled=false;}
}
fileInput.addEventListener("change",()=>openFile(fileInput.files?.[0]));
const params=new URLSearchParams(location.search);
if(params.get("autoload")==="1"){
  fileInput.disabled=true;
  setStatus("Đang nhận bản PPTX từ Dũng Office…");
  (async()=>{
    try{
      const response=await fetch(new URL("document.pptx",location.href),{cache:"no-store",credentials:"same-origin",redirect:"error"});
      if(!response.ok)throw Error("Không nhận được bản PPTX nội bộ.");
      const bytes=await response.blob();
      if(!bytes.size||bytes.size>128*1024*1024)throw Error("Bản PPTX vượt giới hạn.");
      const slide=Math.max(0,Number.parseInt(params.get("slide")||"0",10)||0);
      await openFile(new File([bytes],"DungOffice.pptx",{type:bytes.type}),slide);
    }catch(error){setStatus(String(error),true);fileInput.disabled=false;}
  })();
}
async function startPresentation(first=false){
  if(!loaded)return;
  syncMotionPolicy();
  try{
    if(first)viewer.goToSlide(0);
    await viewer.enterPresentation();
  }catch(err){setStatus(String(err),true);}
}
present.addEventListener("click",()=>startPresentation());
fromStart.addEventListener("click",()=>startPresentation(true));
syncMotionPolicy();
window.addEventListener("pagehide",()=>viewer.destroy(),{once:true});

// Local smoke harness reads only counters, never document bytes or contents.
if(new URLSearchParams(location.search).has("qa")){
  window.dungProbe=Object.freeze({state:()=>({slideCount:viewer.getSlideCount(),slideIndex:viewer.getCurrentSlide(),mode:viewer.getMode(),effects:effectSummary()}),go:(index)=>viewer.goToSlide(index),next:()=>viewer.next(),prev:()=>viewer.prev(),exit:()=>viewer.exitPresentation()});
}
