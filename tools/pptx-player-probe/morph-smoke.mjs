import { chromium } from "playwright";
import { PNG } from "pngjs";
import { mkdir,writeFile } from "node:fs/promises";
import { resolve } from "node:path";
const input=process.argv[2];
if(!input)throw Error("Pass the synthetic two-slide motion fixture");
const output=resolve("qa-output");
await mkdir(output,{recursive:true});
const browser=await chromium.launch();
const reducedMotion=process.env.DUNG_TEST_REDUCED_MOTION==="1";
const creationId=process.env.DUNG_TEST_CREATION_ID==="1";
const prefix=creationId?"motion-creation-id-":reducedMotion?"motion-full-":"motion-";
const report={passed:false,reducedMotion,creationId,frames:[],errors:[],blocked:[]};
try{
  const context=await browser.newContext({viewport:{width:1280,height:800},deviceScaleFactor:1,serviceWorkers:"block",reducedMotion:reducedMotion?"reduce":"no-preference"});
  const base="http://127.0.0.1:4173";
  await context.route("**/*",route=>{
    const url=new URL(route.request().url());
    if(url.origin===base||["blob:","data:"].includes(url.protocol))return route.continue();
    report.blocked.push(url.origin);return route.abort();
  });
  const page=await context.newPage();
  page.on("pageerror",e=>report.errors.push(e.message));
  await page.goto(base+"/?qa=1");
  if(reducedMotion)await page.locator("#fullMotion").check();
  await page.locator("#file").setInputFiles(resolve(input));
  await page.waitForFunction(()=>window.dungProbe?.state().slideCount===2&&!document.querySelector("#present").disabled,null,{timeout:120000});
  const state=await page.evaluate(()=>window.dungProbe.state());
  const effects=state.effects;
  report.compatibility=state.compatibility;
  if(!["normalized","unchanged"].includes(state.compatibility?.mode))throw Error("Native compatibility did not complete");
  if(creationId&&(state.compatibility.mode!=="normalized"||state.compatibility.stats?.identityNames!==2))
    throw Error("Native creationId not mapped to two stable playback names");
  if(effects.morphs!==1)throw Error("Player did not recognize authored Morph");
  await page.evaluate(()=>window.dungProbe.go(0));
  await page.locator("#present").click();
  await page.waitForFunction(()=>window.dungProbe.state().mode==="present",null,{timeout:10000});
  const frame=async(name,ms)=>{
    const png=await page.screenshot({path:resolve(output,prefix+name+".png"),animations:"allow"});
    const {data,width,height}=PNG.sync.read(png);
    let area=0,sx=0,lo=width,hi=-1;
    for(let y=0;y<height;y++)for(let x=0;x<width;x++){
      const k=4*(y*width+x),r=data[k],g=data[k+1],b=data[k+2];
      // Only near-solid pixels from the unique turquoise shape. A Fade of
      // two remote endpoint shapes cannot produce these pixels in between.
      if(Math.abs(r-17)>18||Math.abs(g-177)>18||Math.abs(b-193)>18)continue;
      area++;sx+=x;lo=Math.min(lo,x);hi=Math.max(hi,x);
    }
    const result={name,ms,area,x:area?sx/area:null,width:area?hi-lo+1:0};
    report.frames.push(result);return result;
  };
  await page.waitForTimeout(350);
  const start=await frame("start",0);
  await page.keyboard.press("ArrowRight");
  const clock=Date.now();
  for(const time of [350,750,1150,1550]){
    await page.waitForTimeout(Math.max(0,time-(Date.now()-clock)));
    await frame(String(time),Date.now()-clock);
  }
  await page.waitForTimeout(Math.max(0,2600-(Date.now()-clock)));
  const end=await frame("end",Date.now()-clock);
  const distance=end.x-start.x;
  if(start.area<1000||end.area<1000||distance<200)throw Error("Missing or incorrectly rendered endpoint");
  const interior=report.frames.slice(1,-1).filter(f=>f.x!==null&&
      f.x>start.x+distance*.18&&f.x<end.x-distance*.18&&
      f.area>Math.min(start.area,end.area)*.7&&f.width<Math.max(start.width,end.width)*1.25);
  const progressing=interior.some((a,i)=>interior.slice(i+1).some(b=>b.x-a.x>distance*.08));
  if(interior.length<2||!progressing)throw Error("No moving, near-solid interior frames: fade/cut is not Morph");
  if(report.errors.length||report.blocked.length)throw Error("Runtime error or forbidden network request");
  report.passed=true;
}catch(e){report.failure=String(e);process.exitCode=1;}
finally{
  await browser.close();
  await writeFile(resolve(output,prefix+"report.json"),JSON.stringify(report,null,2));
  console.log(JSON.stringify(report,null,2));
}
