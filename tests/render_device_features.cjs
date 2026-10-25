/* Browser contract tests against local fixtures; never connects to hardware. */
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path');
const {spawn}=require('node:child_process');
const {chromium}=require('../.cache/browser-qa/node_modules/playwright');
const root=path.join(__dirname,'..');
const output=path.resolve(root,process.env.WEBUI_QA_OUTPUT||'output/validation/time-night-eq-usb-20261024');
fs.mkdirSync(output,{recursive:true});
async function start(product,port,usbHost){
  const proc=spawn('python',['-X','utf8','tests/webui_preview.py','--product',product,'--port',String(port),...(usbHost?['--usb-host']:[])],{cwd:root,windowsHide:true,stdio:['ignore','pipe','pipe']});
  let errors='';proc.stderr.on('data',data=>errors+=data);
  await new Promise((resolve,reject)=>{proc.stdout.once('data',resolve);proc.once('error',reject);proc.once('exit',code=>reject(new Error(errors||String(code))));});return proc;
}
async function select(page,id,value){await page.locator('#'+id+'-control').click();await page.locator('#'+id+'-listbox [data-value="'+value+'"]').click();}
(async()=>{
  const browser=await chromium.launch({headless:true}),report={simulated:true,products:[]};
  try {
    for(const [i,[product,usbHost]] of [['anyplay-cube',false],['anyplay-cube',true],['dspbox-pro',false]].entries()){
      const label=product+(usbHost?'-usb-enabled':'');
      const port=8891+i,base=`http://127.0.0.1:${port}/`,server=await start(product,port,usbHost);
      const context=await browser.newContext({viewport:{width:390,height:844},timezoneId:'Asia/Shanghai'});
      try{
        const page=await context.newPage(),errors=[],writes=[],outputRequests=[];page.on('pageerror',error=>errors.push(error.message));
        page.on('request',r=>{if(new URL(r.url()).pathname==='/api/audio/output')outputRequests.push(r.method());});
        page.on('request',r=>{if(r.method()==='POST'&&r.url().includes('/api/'))writes.push({url:new URL(r.url()).pathname,body:r.postDataJSON()});});
        const state=async()=>await(await context.request.get(base+'__test__/state')).json();
        const set=async data=>assert((await context.request.post(base+'__test__/state',{data})).ok());
        await page.goto(base+'#general',{waitUntil:'networkidle'});
        await page.waitForFunction(()=>!document.getElementById('night-save').disabled);
        assert.equal((await state()).timezone,'Asia/Shanghai');
        assert.equal(writes.filter(r=>r.url==='/api/system/time'&&r.body.only_if_unset).length,1);
        assert(!/尚未同步/.test(await page.locator('#device-clock').innerText()));
        const other=await browser.newContext({timezoneId:'Europe/Berlin'}),otherPage=await other.newPage();
        await otherPage.goto(base+'#general',{waitUntil:'networkidle'});await other.close();
        assert.equal((await state()).timezone,'Asia/Shanghai','A later visitor must not replace the device time zone');
        await select(page,'timezone-select','America/New_York');await page.locator('#timezone-save').click();
        await page.waitForFunction(()=>!!document.querySelector('#timezone-msg .ok'));
        assert.equal((await state()).timezone,'America/New_York');
        await page.locator('#night-enabled').check();await page.locator('#night-start').fill('23:00');await page.locator('#night-end').fill('06:00');
        await page.locator('#night-led').fill('0');await set({night_error:true});await page.locator('#night-save').click();
        await page.locator('#night-msg .err').waitFor();await page.waitForTimeout(5200);
        assert.equal(await page.locator('#night-led').inputValue(),'0');assert.equal(await page.locator('#night-start').inputValue(),'23:00');
        assert.equal((await state()).night.enabled,false,'A failed save must not update the device setting');
        await set({night_error:false});await page.locator('#night-save').click();await page.locator('#night-msg .ok').waitFor();
        assert.deepEqual((await state()).night,{enabled:true,start:'23:00',end:'06:00',volume_limit:60,led_limit:0});
        await set({time_trusted:false});await page.waitForFunction(()=>document.getElementById('night-status').textContent.includes('等待时间同步'),{},{timeout:8000});
        assert.equal(await page.locator('#device-clock').innerText(),'尚未同步');
        await page.locator('#time-sync').click();await page.waitForFunction(()=>document.getElementById('device-clock').textContent!=='尚未同步');
        await set({night_active:true});await page.waitForFunction(()=>document.getElementById('night-status').textContent==='夜间模式已生效',{},{timeout:8000});
        await page.locator('#night-end').fill('23:00');const before=writes.filter(r=>r.url==='/api/device/night-mode').length;
        await page.locator('#night-save').click();assert.equal(writes.filter(r=>r.url==='/api/device/night-mode').length,before);
        await page.locator('#night-end').fill('06:00');await page.locator('#night-save').click();await page.locator('#night-msg .ok').waitFor();
        for(const width of [320,390,768,1440])for(const lang of ['zh','en'])for(const theme of ['light','dark']){
          await page.setViewportSize({width,height:900});await page.evaluate(({lang,theme})=>{setLang(lang);setTheme(theme);},{lang,theme});
          assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth+1));
          await page.evaluate(()=>scrollTo(0,0));
          await page.screenshot({path:path.join(output,`${label}-time-night-${width}-${lang}-${theme}.png`),fullPage:true,animations:'disabled'});
        }
        await page.locator('nav [data-tab="audio"]').click();
        assert.equal(await page.locator('#usb-output-card').isVisible(),usbHost);
        assert.equal(await page.locator('#software-eq-card').isVisible(),product==='anyplay-cube');
        const info=await(await context.request.get(base+'api/system/info')).json();
        assert.equal(info.info.capabilities.usb_host,usbHost);
        if(usbHost){
          await page.locator('#usb-auto').uncheck();await page.locator('#usb-auto-save').click();await page.locator('#output-msg .ok').waitFor();
          assert.equal((await state()).output.auto_usb,false);
          await set({output:{auto_usb:true,active_output:'usb',transitioning:false,usb:{connected:true,compatible:true,rate:48000,name:'USB audio '.repeat(12),error:null}}});
          await page.waitForFunction(()=>document.getElementById('output-active').textContent==='USB output',{},{timeout:8000});
          await page.setViewportSize({width:320,height:740});assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth+1));
          await page.screenshot({path:path.join(output,'anyplay-cube-usb-output-320.png'),fullPage:true});
          await set({output:{auto_usb:true,active_output:'usb',transitioning:true,usb:{connected:true,compatible:true,rate:48000,name:'USB audio',error:'stop_failed'}}});
          await page.waitForFunction(()=>document.getElementById('output-error').textContent.includes('Unplug'),{},{timeout:8000});
          assert(!(await page.locator('#output-error').innerText()).includes('Bluetooth'),'An unconfirmed stop must not claim Bluetooth resumed');
        }else{
          assert.deepEqual(outputRequests,[],'A disabled Host must not be queried by the page or polling timer');
          assert(!/\bUSB\b/.test(await page.locator('body').innerText()),'Hidden USB output must not be advertised elsewhere on the page');
          assert.equal((await context.request.get(base+'api/audio/output')).status(),404);
          assert.equal((await context.request.post(base+'api/audio/output',{data:{auto_usb:true}})).status(),404);
          assert.equal((await context.request.get(base+'api/audio/eq')).status(),product==='anyplay-cube'?200:404);
          await page.setViewportSize({width:390,height:844});
          await page.screenshot({path:path.join(output,`${label}-audio-host-disabled.png`),fullPage:true});
        }
        await set({manifest:{webui_schema:2}});await page.reload({waitUntil:'networkidle'});
        assert.equal(await page.locator('#assets-msg').isVisible(),true);assert.equal(await page.locator('#time-card').isVisible(),false);
        assert.deepEqual(errors,[]);report.products.push({product,usb_host:usbHost,passed:true,layouts:16,errors});
      }finally{await context.close();server.kill();}
    }
    fs.writeFileSync(path.join(output,'device-features-results.json'),JSON.stringify(report,null,2));
    console.log('Date/time, night, output and schema browser checks passed.');
  }finally{await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;});
