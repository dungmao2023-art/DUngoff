import { chromium } from "playwright";
import { createHash } from "node:crypto";
import { readFile, mkdir, writeFile } from "node:fs/promises";
import { resolve } from "node:path";

const input=process.argv[2];
if(!input) throw Error("Usage: npm test -- <local.pptx> [slide count]");
const expected=Number(process.argv[3]||11);
const nativeCompat=process.env.DUNG_NATIVE_COMPAT!=="0";
const base="http://127.0.0.1:4173";
const output=resolve("qa-output");
await mkdir(output,{recursive:true});
const digest=async()=>createHash("sha256").update(await readFile(input)).digest("hex");
const before=await digest();
const browser=await chromium.launch({headless:true});
const errors=[], blocked=[], steps=[];
const report={expected,nativeCompat,steps,errors,blocked,passed:false,originalUnchanged:false};
try{
  const context=await browser.newContext({viewport:{width:1280,height:800},serviceWorkers:"block"});
  await context.route("**/*",async route=>{
    const url=new URL(route.request().url());
    if(url.origin===base||["blob:","data:"].includes(url.protocol))return route.continue();
    blocked.push(url.origin);return route.abort();
  });
  const page=await context.newPage();
  page.on("pageerror",e=>errors.push(e.message));
  await page.goto(base+"/?qa=1&nativeCompat="+(nativeCompat?"1":"0"));
  await page.waitForFunction(()=>Boolean(window.dungProbe));
  const start=Date.now();
  await page.locator("#file").setInputFiles(resolve(input));
  await page.waitForFunction(n=>window.dungProbe.state().slideCount===n && document.querySelector("#present").disabled===false,expected,{timeout:120000});
  steps.push({name:"load",slides:expected,ms:Date.now()-start});
  const state=()=>page.evaluate(()=>window.dungProbe.state());
  const initial=await state();
  report.effects=initial.effects;
  report.loadMetrics=initial.loadMetrics;
  if(!report.loadMetrics||!Number.isFinite(report.loadMetrics.totalMs)||!Number.isFinite(report.loadMetrics.viewerMs))throw Error("Missing load timing");
  const budget=Number(process.env.DUNG_MAX_LOAD_MS||0);
  if(budget>0&&report.loadMetrics.totalMs>budget)throw Error("Load time exceeds configured budget: "+report.loadMetrics.totalMs+" ms");
  report.compatibility=initial.compatibility;
  if(!report.compatibility||!report.effects)throw Error("Missing playback diagnostics");
  if(nativeCompat&&!["normalized","unchanged"].includes(report.compatibility.mode))
    throw Error("Native compatibility pass failed: "+(report.compatibility.error||report.compatibility.mode));
  if(!nativeCompat&&report.compatibility.mode!=="disabled")throw Error("A/B original mode not honored");
  for(const [env,key] of [["DUNG_EXPECT_MORPHS","morphs"],["DUNG_EXPECT_ENTRANCES","entrances"]]){
    if(process.env[env]===undefined)continue;
    const count=report.compatibility.stats?.[key];
    if(!nativeCompat||count!==Number(process.env[env]))throw Error("Source OOXML "+key+" mismatch: "+count);
  }
  steps.push({name:"source compatibility diagnostics",passed:true});
  report.navigationMs=[];
  const go=async index=>{
    const begin=Date.now();
    await page.evaluate(i=>window.dungProbe.go(i),index);
    await page.waitForFunction(i=>window.dungProbe.state().slideIndex===i,index);
    await page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
    report.navigationMs.push({index,ms:Date.now()-begin});
  };
  await go(expected-1);await go(0);await go(Math.max(0,expected-2));
  steps.push({name:"navigation",passed:true});
  const presentStart=Date.now();
  await page.locator("#present").click();
  await page.waitForFunction(()=>window.dungProbe.state().mode==="present",null,{timeout:10000});
  steps.push({name:"present",passed:true,ms:Date.now()-presentStart});
  await page.screenshot({path:resolve(output,"presentation-start.png")});
  await page.keyboard.press("ArrowRight");
  await page.waitForFunction(n=>window.dungProbe.state().slideIndex===n-1,expected,{timeout:20000});
  steps.push({name:"presenter keyboard next",passed:true});
  await page.waitForTimeout(500);
  await page.screenshot({path:resolve(output,"presentation-after.png")});
  await page.evaluate(()=>window.dungProbe.exit());
  await page.waitForFunction(()=>window.dungProbe.state().mode!=="present");
  steps.push({name:"exit",passed:true});
  report.originalUnchanged=before===await digest();
  if(errors.length||!report.originalUnchanged||blocked.length)throw Error("Runtime error, unexpected network request or original changed");
  report.passed=true;
}catch(error){report.failure=String(error);process.exitCode=1;}
finally{
  await browser.close();
  await writeFile(resolve(output,nativeCompat?"report.json":"report-original.json"),JSON.stringify(report,null,2));
  console.log(JSON.stringify(report,null,2));
}
