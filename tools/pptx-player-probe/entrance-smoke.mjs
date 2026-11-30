import {chromium} from "playwright";
import {PNG} from "pngjs";
import {mkdir,writeFile} from "node:fs/promises";
import {resolve} from "node:path";
const file=process.argv[2];
if(!file)throw Error("Pass the generated entrance fixture");
const output=resolve("qa-output");
await mkdir(output,{recursive:true});
const browser=await chromium.launch();
const report={passed:false,frames:[],checks:{},errors:[],blocked:[]};
try{
  const base="http://127.0.0.1:4173";
  const context=await browser.newContext({viewport:{width:1280,height:800},deviceScaleFactor:1,serviceWorkers:"block"});
  await context.route("**/*",route=>{
    const u=new URL(route.request().url());
    if(u.origin===base||["blob:","data:"].includes(u.protocol))return route.continue();
    report.blocked.push(u.origin);return route.abort();
  });
  const page=await context.newPage();
  page.on("pageerror",e=>report.errors.push(e.message));
  await page.goto(base+"/?qa=1");
  await page.locator("#file").setInputFiles(resolve(file));
  await page.waitForFunction(()=>window.dungProbe?.state().slideCount===2&&!document.querySelector("#present").disabled,null,{timeout:120000});
  await page.evaluate(()=>window.dungProbe.go(0));
  await page.locator("#present").click();
  await page.waitForFunction(()=>window.dungProbe.state().mode==="present");
  const frame=async(name)=>{
    const png=PNG.sync.read(await page.screenshot({path:resolve(output,"entrance-"+name+".png"),animations:"allow"}));
    const result=[];
    const colors=[[210,35,40],[30,80,210],[20,150,60]];
    for(let index=0;index<3;index++){
      const c=colors[index];let area=0,solid=0,lo=png.width,hi=-1,top=png.height,bottom=-1;
      for(let y=0;y<png.height;y++)for(let x=0;x<png.width;x++){
        const k=4*(y*png.width+x),v=[png.data[k],png.data[k+1],png.data[k+2]];
        // Match the direction of the color from white, including translucent pixels.
        const direction=c.map(t=>255-t),delta=v.map(t=>255-t);
        const alpha=delta.reduce((s,t,i)=>s+t*direction[i],0)/direction.reduce((s,t)=>s+t*t,0);
        if(alpha<.18||alpha>1.08||delta.some((t,i)=>Math.abs(t-alpha*direction[i])>15))continue;
        area++;if(alpha>.9)solid++;lo=Math.min(lo,x);hi=Math.max(hi,x);top=Math.min(top,y);bottom=Math.max(bottom,y);
      }
      result.push({area,solid,width:area?hi-lo+1:0,height:area?bottom-top+1:0});
    }
    report.frames.push({name,objects:result});return result;
  };
  await page.waitForTimeout(300);
  const before=await frame("before");
  await page.keyboard.press("ArrowRight");
  const clock=Date.now(),middle=[];
  for(const t of [250,500,850,1200,1600]){
    await page.waitForTimeout(Math.max(0,t-(Date.now()-clock)));
    middle.push(await frame(String(t)));
  }
  await page.waitForTimeout(Math.max(0,2700-(Date.now()-clock)));
  const end=await frame("end");
  report.checks.endpoints=end.every((o,i)=>o.area>1000&&before[i].area<o.area*.05);
  report.checks.wipe=middle.some(f=>f[0].area>end[0].area*.12&&f[0].area<end[0].area*.88&&f[0].height>end[0].height*.85&&f[0].width<end[0].width*.9&&f[0].solid>f[0].area*.85);
  report.checks.fade=middle.some(f=>f[1].area>end[1].area*.85&&f[1].solid<f[1].area*.5);
  report.checks.grow=middle.some(f=>f[2].area>end[2].area*.05&&f[2].area<end[2].area*.75&&f[2].width<end[2].width*.95&&f[2].height<end[2].height*.95);
  // Grow is a geometric check only, not yet proof of rotation fidelity.
  if(Object.values(report.checks).some(v=>!v)||report.errors.length||report.blocked.length)throw Error("Entrance motion or visibility mismatch; see frames");
  report.passed=true;
}catch(e){report.failure=String(e);process.exitCode=1;}
finally{
  await browser.close();
  await writeFile(resolve(output,"entrance-report.json"),JSON.stringify(report,null,2));
  console.log(JSON.stringify(report,null,2));
}
