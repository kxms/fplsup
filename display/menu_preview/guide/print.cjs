const {chromium} = require('playwright-core');
const path = require('node:path');
const {pathToFileURL} = require('node:url');
const assert = require('node:assert/strict');
const fs = require('node:fs');
(async()=>{
 const dir = path.resolve(process.argv[2]);
 const url = pathToFileURL(path.join(dir,'fpLSup.html')).href;
 const browser = await chromium.launch({channel:'chrome'});
 try {
  for (const lang of ['zh','en']){
   const page=await browser.newPage({viewport:{width:800,height:1200},deviceScaleFactor:2});
   page.setDefaultTimeout(6000);
   await page.goto(url+'#'+lang+'/tools');
   await page.evaluate(()=>document.fonts.ready);
   const current = page.locator('main.active section.active');
   await current.locator('.next').evaluate(el=>el.style.display='none');
   await current.screenshot({path:path.join(dir,'TOOLS-guide-'+lang+'.png')});
   await page.locator('main.active .switch').click();
   await page.waitForFunction(()=>document.querySelector('main.active section.active').id===location.hash.slice(1));
   assert.equal(page.url().split('#')[1], (lang==='en'?'zh':'en')+'/tools');
   await page.locator('main.active .switch').click();
   await page.waitForFunction(()=>document.querySelector('main.active section.active').id===location.hash.slice(1));
   await current.locator('.m3').click();
   assert.equal(await page.locator('dialog[open]').count(),1);
   await page.keyboard.press('Escape');
   await page.goto(url+'#'+lang+'/index');
   const links = await page.locator('main.active .toc a').evaluateAll(as=>as.map(a=>a.hash));
   for (const width of [390,1280]) {
    await page.setViewportSize({width,height:900});
    for(const hash of links){
     await page.goto(url+hash);
     await page.waitForFunction(hash=>document.querySelector('main.active section.active').id===hash.slice(1),hash);
     assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),hash);
    }
   }
   await page.goto(url+'#'+lang+'/index');
   await page.setViewportSize({width:794,height:1123}); await page.emulateMedia({media:'print'});
   await page.evaluate(()=>document.fonts.ready);
   const sizes = await page.locator('main.active section').evaluateAll(nodes=>nodes.map(s=>{
    const rect = s.getBoundingClientRect();
    return [s.id, Math.round(rect.bottom-s.querySelector('footer').getBoundingClientRect().bottom)];
   }));
   assert.equal(sizes.length, 19);
   for (const [id, space] of sizes) assert.ok(space >= 40, id+' footer too close to print edge');
   console.log(lang, sizes.length, 'chapters passed');
   assert.ok(await page.evaluate(()=>[...document.images].every(i=>i.naturalWidth===1024&&i.naturalHeight===682)));
   fs.mkdirSync(path.join(dir,'output/pdf'),{recursive:true});
   await page.pdf({path:path.join(dir,'output/pdf/fpLSup-'+lang+'.pdf'),printBackground:true,preferCSSPageSize:true,outline:true});
   await page.close();
  }
 } finally {await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1});
