import {createPptxViewer} from "pptx-vanilla-viewer";
const fileInput=document.querySelector("#file"), status=document.querySelector("#status"), present=document.querySelector("#present");
let loaded=false, started=0, generation=0;
const setStatus=(message,error=false)=>{status.textContent=message;status.dataset.error=String(error);};
const viewer=createPptxViewer(document.querySelector("#host"),{
  editable:false, showToolbar:true, showThumbnails:true,
  onLoad:({slideCount})=>{loaded=true;present.disabled=false;setStatus(`Đã đọc ${slideCount} slide · ${Math.round(performance.now()-started)} ms. Chưa nghiệm thu Morph.`);},
  onError:(message)=>{loaded=false;present.disabled=true;setStatus(String(message),true);}
});
fileInput.addEventListener("change",async()=>{
  const file=fileInput.files?.[0];if(!file)return;
  const request=++generation;loaded=false;present.disabled=true;fileInput.disabled=true;started=performance.now();
  setStatus("Đang đọc PPTX từ bộ nhớ cục bộ…");
  try{await viewer.loadFile(file);}catch(err){if(request===generation)setStatus(String(err),true);}
  finally{if(request===generation)fileInput.disabled=false;}
});
present.addEventListener("click",async()=>{if(!loaded)return;try{await viewer.enterPresentation();}catch(err){setStatus(String(err),true);}});
window.addEventListener("pagehide",()=>viewer.destroy(),{once:true});
