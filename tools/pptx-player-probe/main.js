import {createPptxViewer} from "pptx-vanilla-viewer";
import "pptx-vanilla-viewer/styles.css";
import {prepareNativePlayback} from "./native-compat.js";
const fileInput=document.querySelector("#file"), status=document.querySelector("#status"), present=document.querySelector("#present");
let loaded=false, started=0, generation=0;
let compatibility={mode:"not-run",stats:null,error:null};
let loadedEffects=null,loadMetrics=null;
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
  const s=loadedEffects??effectSummary();
  const stats=compatibility.stats;
  const detail=stats?` · OOXML gốc: ${stats.morphs} Morph, ${stats.entrances} Entrance; chuẩn hóa ${stats.automaticGroups} nhóm tự chạy, ${stats.identityNames} định danh`:
    compatibility.mode==="fallback"?" · Không chuẩn hóa được; đang phát bản gốc":"";
  effectCount.textContent=`Player đọc: ${s.transitions} Transition · ${s.morphs} Morph · ${s.nativeAnimations} mục Animation gốc (chưa xác nhận phát đúng)${detail}`;
}

const setStatus=(message,error=false)=>{status.textContent=message;status.dataset.error=String(error);};
const viewer=createPptxViewer(host,{
  editable:false, readOnly:true, autosave:false, googleFonts:false, allowExternalContent:false,
  showToolbar:true, showThumbnails:true,
  onSlideChange:(index)=>{host.dataset.currentSlide=String(index);},
  onLoad:({slideCount})=>{host.dataset.slideCount=String(slideCount);loaded=true;},
  onError:(message)=>{loaded=false;present.disabled=true;fromStart.disabled=true;setStatus(String(message),true);}
});
async function openFile(file,initialSlide=0){
  if(!file)return;
  const request=++generation;loaded=false;present.disabled=true;fromStart.disabled=true;effectCount.textContent="";fileInput.disabled=true;started=performance.now();
  host.dataset.slideCount="0";
  loadedEffects=null;loadMetrics=null;
  setStatus("Đang đọc PPTX từ bộ nhớ cục bộ…");
  try{
    compatibility={mode:"disabled",stats:null,error:null};
    let playbackFile=file;
    // Local playback copy only. Use nativeCompat=0 for an unmodified A/B comparison.
    if(new URLSearchParams(location.search).get("nativeCompat")!=="0"){
      try{
        const prepared=await prepareNativePlayback(file);
        if(request!==generation)return;
        playbackFile=prepared.file;
        compatibility={mode:playbackFile===file?"unchanged":"normalized",stats:prepared.stats,error:null};
      }catch(err){
        if(request!==generation)return;
        compatibility={mode:"fallback",stats:null,error:String(err)};
      }
    }
    if(request!==generation)return;
    const viewerStart=performance.now();
    await viewer.loadFile(playbackFile);
    if(request!==generation||!loaded)return;
    if(initialSlide>0)viewer.goToSlide(Math.min(initialSlide,viewer.getSlideCount()-1));
    const viewerMs=Math.round(performance.now()-viewerStart);
    loadedEffects=effectSummary();
    loadMetrics={viewerMs,totalMs:Math.round(performance.now()-started),inputBytes:file.size,playbackBytes:playbackFile.size};
    updateEffectCount();
    present.disabled=false;fromStart.disabled=false;
    setStatus(`Đã đọc ${viewer.getSlideCount()} slide · ${Math.round(performance.now()-started)} ms. Chưa nghiệm thu Morph.`);
  }catch(err){if(request===generation){loaded=false;present.disabled=true;fromStart.disabled=true;setStatus(String(err),true);}}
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
  window.dungProbe=Object.freeze({state:()=>({slideCount:viewer.getSlideCount(),slideIndex:viewer.getCurrentSlide(),mode:viewer.getMode(),effects:loadedEffects,loadMetrics,compatibility:{...compatibility}}),go:(index)=>viewer.goToSlide(index),next:()=>viewer.next(),prev:()=>viewer.prev(),exit:()=>viewer.exitPresentation()});
}
