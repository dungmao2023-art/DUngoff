import {chromium} from "playwright";
import {readFile} from "node:fs/promises";
const reportFile=process.argv[2];
if(!reportFile)throw Error("Expected launcher URL file");
const url=new URL((await readFile(reportFile,"utf8")).trim());
if(url.protocol!=="http:"||url.hostname!=="127.0.0.1"||!url.searchParams.has("autoload"))
  throw Error("Expected explicit loopback handoff");
const expectedSlide=Number(url.searchParams.get("slide")||0);
if(!Number.isInteger(expectedSlide)||expectedSlide<0||expectedSlide>1)throw Error("Unexpected fixture slide");
url.searchParams.set("qa","1");
const browser=await chromium.launch();
const errors=[],blocked=[];
try{
  const context=await browser.newContext({serviceWorkers:"block"});
  await context.route("**/*",route=>{
    const u=new URL(route.request().url());
    if(u.origin===url.origin||["blob:","data:"].includes(u.protocol))return route.continue();
    blocked.push(u.origin);return route.abort();
  });
  const page=await context.newPage();
  page.on("pageerror",e=>errors.push(e.message));
  await page.goto(url.href);
  await page.waitForFunction(()=>window.dungProbe?.state().slideCount===2 &&
    window.dungProbe.state().slideIndex===Number(new URLSearchParams(location.search).get("slide")||0) && !document.querySelector("#present").disabled,
    null,{timeout:120000});
  const before=await page.evaluate(()=>window.dungProbe.state());
  if(before.slideIndex!==expectedSlide||!["normalized","unchanged"].includes(before.compatibility?.mode))
    throw Error("Handoff did not complete native compatibility");
  await page.locator("#present").click();
  await page.waitForFunction(()=>window.dungProbe.state().mode==="present");
  const actual=await page.evaluate(()=>window.dungProbe.state().slideIndex);
  if(actual!==expectedSlide)throw Error("Presentation started on incorrect slide: "+actual);
  await page.keyboard.press("Escape");
  await page.waitForFunction(()=>window.dungProbe.state().mode!=="present");
  if(errors.length||blocked.length)throw Error(JSON.stringify({errors,blocked}));
  console.log("PASS native launcher -> browser -> correct current slide -> present -> Escape");
}finally{
  await browser.close();
}
