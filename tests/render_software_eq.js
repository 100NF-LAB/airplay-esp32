/* Dedicated EQ UI checks against the local stateful fixture. Never uses hardware.
 * python tests/webui_preview.py --product anyplay-cube --port 8893
 * node tests/render_software_eq.js
 */
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path');
const {chromium}=require('../.cache/browser-qa/node_modules/playwright');
const base=process.env.EQ_QA_BASE||'http://127.0.0.1:8893';
const output=path.resolve(__dirname,'../output/validation/software-eq-20261024');
const behaviorOnly=process.env.EQ_QA_BEHAVIOR_ONLY==='1';
fs.mkdirSync(output,{recursive:true});
const delay=ms=>new Promise(r=>setTimeout(r,ms));
async function setup(value){const r=await fetch(base+'/__test__/eq',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(value)});assert(r.ok);}
async function status(){return(await fetch(base+'/api/audio/eq')).json();}
async function choose(page,id,value){await page.locator('#'+id+'-control').click();await page.locator('#'+id+'-listbox [data-value="'+value+'"]').click();assert.equal(await page.locator('#'+id).inputValue(),value);}
async function ready(page){await page.goto(base+'/eq');await page.waitForFunction(()=>!document.getElementById('eq-controls').disabled);await page.locator('#eq-mode-control').waitFor();}
async function previewed(){for(let n=0;n<100;n++){if((await status()).preview.active){await delay(150);return;}await delay(40);}throw Error('No preview');}
async function gainIs(gain){for(let n=0;n<100;n++){if((await status()).config.bands[0].gain_db===gain)return;await delay(40);}throw Error('Preview gain not applied: '+gain);}
async function layout(page,label){const m=await page.evaluate(()=>({w:innerWidth,s:document.documentElement.scrollWidth,visible:getComputedStyle(document.body).visibility}));assert(m.s<=m.w+1,label+': page overflow '+JSON.stringify(m));assert.equal(m.visible,'visible');assert.equal(await page.locator('select:not(.ui-select-native)').count(),0);return m;}
(async()=>{
 const browser=await chromium.launch({headless:true}),errors=[],layouts=[];
 try{
  for(const width of behaviorOnly?[]:[320,390,768,1440])for(const lang of ['zh','en'])for(const theme of ['light','dark','system']){
   await setup({reset:true});const context=await browser.newContext({viewport:{width,height:900},colorScheme:'dark'});
   await context.addInitScript(({lang,theme})=>{localStorage.setItem('lang',lang);localStorage.setItem('ui-theme',theme);},{lang,theme});
   const page=await context.newPage();page.on('pageerror',e=>errors.push(e.message));await ready(page);
   assert.equal(await page.locator('#eq-preset').inputValue(),'original');assert.equal(await page.locator('#eq-sliders input').count(),1);
   assert.deepEqual(await page.locator('#eq-preset option').evaluateAll(xs=>xs.map(x=>x.value)),['custom','original','bass','treble','vocal','soft']);
   await choose(page,'eq-mode','advanced');assert.equal(await page.locator('#eq-filter-list .eq-filter').count(),15);
   for(let i=1;i<15;i++)await page.locator('#eq-enabled-'+i).check();
   await choose(page,'eq-type-0','high_pass');assert.equal(await page.locator('#eq-q-0').inputValue(),'0.707');assert(await page.locator('#eq-gain_db-0').isDisabled());
   assert(await page.locator('#eq-q-0').evaluate(x=>x.checkValidity()));assert.equal(await page.locator('#eq-slider-0').getAttribute('max'),'1000');
   assert.equal(await page.locator('#eq-sliders input').count(),15);
   const label=`${width}-${lang}-${theme}`;layouts.push({label,...await layout(page,label)});
   assert.equal(await page.locator('html').getAttribute('data-theme'),theme==='system'?'dark':theme);
   if(theme==='dark'&&lang==='zh')await page.screenshot({path:path.join(output,label+'.png'),fullPage:true});
   await page.locator('#eq-cancel').click();await context.close();
  }
  await setup({reset:true});const context=await browser.newContext({viewport:{width:390,height:844}});
  await context.addInitScript(()=>{localStorage.setItem('lang','en');const original=window.setInterval;window.setInterval=(fn,ms,...args)=>original(fn,ms===10000?600:ms,...args);});
  const page=await context.newPage();page.on('pageerror',e=>errors.push(e.message));await ready(page);
  await choose(page,'eq-mode','advanced');await page.locator('#eq-gain_db-0').fill('3.5');await previewed();
  let s=await status();assert.equal(s.config.bands[0].gain_db,3.5);assert.equal(s.saved.bands[0].gain_db,0);
  await choose(page,'eq-mode','standard');await delay(250);s=await status();assert.equal(s.config.bands[0].gain_db,3.5);
  await choose(page,'eq-mode','advanced');assert.equal(await page.locator('#eq-gain_db-0').inputValue(),'3.5');
  // A slider change while a heartbeat is in flight must still be auditioned.
  let holdHeartbeat=true,releaseHeartbeat,heartbeatSeen;
  const sawHeartbeat=new Promise(resolve=>heartbeatSeen=resolve);
  await page.route('**/api/audio/eq',async route=>{
   const body=route.request().method()==='POST'?route.request().postDataJSON():null;
   if(body&&body.action==='heartbeat'&&holdHeartbeat){holdHeartbeat=false;heartbeatSeen();await new Promise(resolve=>releaseHeartbeat=resolve);}
   await route.continue();
  });
  await Promise.race([sawHeartbeat,delay(4000).then(()=>{throw Error('Heartbeat missing');})]);
  await page.locator('#eq-gain_db-0').fill('4.5');await delay(250);releaseHeartbeat();await gainIs(4.5);
  await page.unroute('**/api/audio/eq');
  // The device accepted this preview but its response was lost. The same page
  // must reacquire its lease with the acknowledged sequence, without waiting30s.
  let loseResponse=true;
  await page.route('**/api/audio/eq',async route=>{
   const body=route.request().method()==='POST'?route.request().postDataJSON():null;
   if(body&&body.action==='preview'&&loseResponse){loseResponse=false;await route.fetch();await route.abort('failed');}
   else await route.continue();
  });
  await page.locator('#eq-gain_db-0').fill('5');await page.waitForFunction(()=>document.getElementById('eq-notice').textContent.includes('Preview stopped'));
  assert.equal((await status()).config.bands[0].gain_db,5);assert.equal(await page.locator('#eq-controls').evaluate(x=>x.disabled),false);
  await page.locator('#eq-gain_db-0').fill('3.5');await gainIs(3.5);await page.unroute('**/api/audio/eq');
  // A second browser cannot silently steal a preview. The draft remains local on failure.
  const second=await browser.newContext(),other=await second.newPage();await other.goto(base+'/eq');await other.waitForFunction(()=>document.getElementById('eq-notice').textContent.length>0&&document.getElementById('eq-controls').disabled);
  const acquire=await fetch(base+'/api/audio/eq',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action:'acquire',client_id:'another-browser-client',base_revision:s.revision})});assert.equal(acquire.status,409);
  await setup({save_error:true});await page.locator('#eq-save').click();await page.waitForFunction(()=>document.getElementById('eq-notice').textContent.includes('Could not finish saving'));
  assert.equal(await page.locator('#eq-gain_db-0').inputValue(),'3.5');s=await status();assert.equal(s.config.bands[0].gain_db,0);assert(!s.preview.active);
  await setup({save_error:false});await page.locator('#eq-save').click();await page.waitForFunction(()=>document.getElementById('eq-notice').textContent==='Saved');s=await status();assert.equal(s.saved.bands[0].gain_db,3.5);
  await choose(page,'eq-preset','bass');await page.locator('#eq-save').click();await page.waitForFunction(()=>document.getElementById('eq-notice').textContent==='Saved');
  await choose(page,'eq-preset','custom');assert.equal(await page.locator('#eq-gain_db-0').inputValue(),'3.5');await previewed();
  // Cancel the leave dialog preserves preview; Save and leave persists it.
  await page.locator('#eq-back').click();await page.locator('#eq-leave-dialog').waitFor({state:'visible'});await page.locator('#eq-leave-cancel').click();assert(page.url().endsWith('/eq'));
  await page.locator('#eq-gain_db-0').fill('4');await page.locator('#eq-back').click();await page.locator('#eq-leave-save').click();await page.waitForURL('**/#audio');assert.equal((await status()).saved.bands[0].gain_db,4);
  await ready(page);await page.locator('#eq-gain_db-0').fill('5');await previewed();await page.locator('#eq-back').click();await page.locator('#eq-leave-discard').click();await page.waitForURL('**/#audio');assert.equal((await status()).saved.bands[0].gain_db,4);
  await ready(page);await page.locator('#eq-gain_db-0').fill('6');await previewed();await setup({advance_ms:31000});s=await status();assert(!s.preview.active);assert.equal(s.config.bands[0].gain_db,4);
  await context.close();await second.close();
  // Browser storage denial keeps the page usable. Schema mismatch locks audio editing.
  await setup({reset:true});const restricted=await browser.newContext();await restricted.addInitScript(()=>{Storage.prototype.getItem=function(){throw new Error('denied');};Storage.prototype.setItem=function(){throw new Error('denied');};});
  const restrictedPage=await restricted.newPage();await ready(restrictedPage);await layout(restrictedPage,'storage-denied');await restricted.close();
  const mismatch=await browser.newContext(),bad=await mismatch.newPage();await bad.route('**/product-manifest.json',r=>r.fulfill({json:{product_id:'anyplay-cube',webui_schema:2}}));await bad.goto(base+'/eq');await bad.waitForFunction(()=>/match|匹配/.test(document.getElementById('eq-notice').textContent));assert(await bad.locator('#eq-controls').evaluate(x=>x.disabled));assert.equal((await status()).preview.active,false);await mismatch.close();
  assert.deepEqual(errors,[]);fs.writeFileSync(path.join(output,behaviorOnly?'recovery-results.json':'results.json'),JSON.stringify({layouts,behaviors:'presets; 15 bands; themed selects; shared standard/advanced; HP defaults; pending preview during heartbeat; lost response resume; single owner; save failure; custom preservation; three-way leave; expiry; storage denial; schema mismatch',errors},null,2));
  console.log(`EQ browser QA passed: ${layouts.length} layouts and behavior checks. Screenshots: ${output}`);
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
