/* Isolated browser QA. APIs/WebSockets are local fixtures; no hardware is used.
 * npm --prefix .cache/browser-qa install playwright
 * npx --prefix .cache/browser-qa playwright install chromium --only-shell
 * node tests/render_product_webui.js
 * WEBUI_QA_QUICK=1: one layout per product plus behavior checks.
 * WEBUI_QA_BEHAVIOR_ONLY=1: interactions only.
 */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require('../.cache/browser-qa/node_modules/playwright');
const root = path.join(__dirname, '..');
const output = path.resolve(root, process.env.WEBUI_QA_OUTPUT || 'output/validation/webui-product-20261024');
fs.mkdirSync(output, { recursive: true });
const quick = process.env.WEBUI_QA_QUICK === '1', behaviorOnly = process.env.WEBUI_QA_BEHAVIOR_ONLY === '1';
const viewports = { narrow: { width: 320, height: 740 }, mobile: { width: 390, height: 844 },
  tablet: { width: 768, height: 1024 }, compactDesktop: { width: 1024, height: 800 }, desktop: { width: 1440, height: 1000 } };
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
const tabsFor = product => product === 'anyplay-cube' ? ['wifi', 'bt', 'audio', 'general', 'system'] : ['wifi', 'audio', 'general', 'system'];

async function preview(product, port) {
  const server = spawn(process.env.PYTHON || 'python', ['-X', 'utf8', 'tests/webui_preview.py', '--product', product, '--port', String(port)],
    { cwd: root, windowsHide: true, stdio: ['ignore', 'pipe', 'pipe'] });
  let errors = '';
  server.stderr.on('data', data => { errors += String(data); });
  await new Promise((resolve, reject) => {
    server.stdout.once('data', resolve); server.once('error', reject);
    server.once('exit', code => reject(new Error(`Preview failed ${code}: ${errors}`)));
  });
  return server;
}
async function connectLogs(page) {
  await page.routeWebSocket('**/ws/logs', socket => { socket.send('I (2500) mdns: local management ready\nW (2520) preview: simulated log stream\n'); });
}
async function ready(page) {
  await page.waitForFunction(() => document.getElementById('hostname-input') && !document.getElementById('hostname-input').disabled);
  await page.locator('#theme-select-control:not(:disabled)').waitFor();
}
async function choose(page, id, value) {
  await page.locator(`#${id}-control`).click();
  await page.locator(`#${id}-listbox [role="option"][data-value="${value}"]`).click();
  assert.equal(await page.locator(`#${id}`).inputValue(), value);
}
async function tab(page, name) {
  await page.locator(`nav [data-tab="${name}"]`).click();
  assert.equal(await page.locator(`nav [data-tab="${name}"]`).getAttribute('aria-selected'), 'true');
}
async function layout(page, label) {
  const metrics = await page.evaluate(() => ({ width: innerWidth, scroll: document.documentElement.scrollWidth,
    visible: getComputedStyle(document.body).visibility, height: document.body.getBoundingClientRect().height }));
  assert(metrics.scroll <= metrics.width + 1, `${label}: page overflow ${metrics.scroll}/${metrics.width}`);
  assert.equal(metrics.visible, 'visible', `${label}: page hidden`);
  assert(metrics.height > 100, `${label}: empty page`);
  const nav = page.locator('nav[role="tablist"]');
  if (await nav.count()) {
    const box = await nav.boundingBox(), viewport = page.viewportSize();
    const title = await page.locator('#app-title').boundingBox(), version = await page.locator('#app-subtitle').boundingBox();
    const preferences = await page.locator('.shell-preferences').boundingBox();
    if (viewport.width < 1024) {
      assert(box.y >= viewport.height / 2 && box.y + box.height <= viewport.height + 1, `${label}: bottom nav outside viewport`);
      assert(preferences.y < 120 && title.y < 100 && version.y < 120, `${label}: mobile header controls misplaced`);
      const buttons = page.locator('.tab-panel.active button:visible:not(:disabled)');
      if (await buttons.count()) {
        await buttons.last().scrollIntoViewIfNeeded();
        const button = await buttons.last().boundingBox();
        assert(button.y + button.height <= box.y + 1, `${label}: bottom nav covers last action`);
      }
    } else {
      assert(box.x < 224 && box.width <= 224, `${label}: sidebar misplaced`);
      const logo = await page.locator('.brand-logo').boundingBox();
      assert(title.x < 224 && version.x < 224 && preferences.x < 224, `${label}: branding/preferences not in sidebar`);
      assert(title.y >= logo.y + logo.height && version.y >= title.y + title.height, `${label}: icon/name/version ordering`);
      assert(preferences.y >= box.y + box.height, `${label}: preferences must follow navigation`);
    }
  }
  await page.evaluate(() => scrollTo(0, 0));
  return metrics;
}
async function menuCheck(page, id, label) {
  const trigger = page.locator(`#${id}-control`), menu = page.locator(`#${id}-listbox`);
  const before = await page.locator(`#${id}`).inputValue();
  await trigger.focus(); await page.keyboard.press('Space'); await menu.waitFor({ state: 'visible' });
  assert.equal(await trigger.getAttribute('aria-expanded'), 'true');
  const box = await menu.boundingBox(), viewport = page.viewportSize();
  assert(box.x >= 0 && box.y >= 0 && box.x + box.width <= viewport.width + 1 && box.y + box.height <= viewport.height + 1, `${label}: menu outside viewport`);
  const colors = await menu.evaluate(el => { const css = getComputedStyle(el); return { bg: css.backgroundColor, fg: css.color }; });
  assert.notEqual(colors.bg, 'rgba(0, 0, 0, 0)', `${label}: unthemed menu`); assert.notEqual(colors.bg, colors.fg);
  await page.keyboard.press('End');
  assert(await trigger.getAttribute('aria-activedescendant'), `${label}: keyboard selection absent`);
  await page.screenshot({ path: path.join(output, `${label}.png`), fullPage: false });
  await page.keyboard.press('Escape');
  assert.equal(await menu.isVisible(), false); assert.equal(await page.locator(`#${id}`).inputValue(), before, 'Escape must not select');
  assert.equal(await page.evaluate(() => document.activeElement.id), `${id}-control`);
}
async function layoutMatrix(browser, product, base) {
  const results = [], sizes = quick ? { mobile: viewports.mobile } : viewports;
  for (const [size, viewport] of Object.entries(sizes)) {
    for (const lang of quick ? ['en'] : ['zh', 'en']) {
      for (const theme of quick ? ['dark'] : ['light', 'dark', 'system']) {
        const effective = theme === 'system' ? 'dark' : theme;
        const context = await browser.newContext({ viewport, colorScheme: effective });
        await context.addInitScript(({ lang, theme }) => { localStorage.setItem('lang', lang); localStorage.setItem('ui-theme', theme); }, { lang, theme });
        const page = await context.newPage(), errors = [], requests = [];
        page.on('pageerror', error => errors.push(error.message)); page.on('dialog', dialog => dialog.accept());
        page.on('response', response => {
          const route = new URL(response.url()).pathname;
          if (route.startsWith('/api/')) requests.push(route);
          if (response.status() >= 400 && (route.startsWith('/api/') || /\.(js|css)$/.test(route))) errors.push(`HTTP ${response.status()} ${route}`);
        });
        await connectLogs(page);
        try {
          if (product !== 'generic') {
            await page.goto(base, { waitUntil: 'networkidle' }); await ready(page);
            assert.equal(await page.locator('html').getAttribute('data-theme'), effective);
            assert.deepEqual(await page.locator('nav [data-tab]:visible').evaluateAll(elements => elements.map(el => el.dataset.tab)), tabsFor(product));
            assert.equal(await page.locator('#hostname-card').evaluate(el => el.closest('.tab-panel').id), 'panel-general');
            assert.equal(await page.locator('#eq-link').isVisible(), false, 'Generic hardware EQ shortcut is isolated');
            assert.equal(await page.locator('#software-eq-card').evaluate(el => el.hidden), product !== 'anyplay-cube');
            if (product === 'anyplay-cube') {
              for (const id of ['bt-codec', 'bt-volume-sync', 'audio-sync-offset', 'chan-mode'])
                assert.equal(await page.locator('#' + id).evaluate(el => el.closest('.tab-panel').id), 'panel-audio', `${id} belongs to Audio`);
            } else assert.equal(await page.locator('#volume-protection-card').evaluate(el => el.closest('.tab-panel').id), 'panel-audio');
            for (const name of tabsFor(product)) {
              await tab(page, name);
              const visibleCopy = await page.locator(`#panel-${name}`).innerText();
              assert(!/\?{3,}/.test(visibleCopy), 'UTF-8 content corrupted');
              assert(!/speaker_absolute_volume|LOCAL DEVICE CONTROL|本地设备控制|音频与显示设置/.test(visibleCopy), 'Internal or obsolete copy remains visible');
              if (product === 'anyplay-cube') assert(!/屏幕|息屏/.test(visibleCopy), 'Cube shows unsupported controls');
              const label = `${product}-${size}-${name}-${lang}-${theme}`, metrics = await layout(page, label);
              await page.screenshot({ path: path.join(output, `${label}.png`), fullPage: true, animations: 'disabled' });
              results.push({ product, size, lang, theme, page: name, ...metrics });
            }
            await menuCheck(page, 'theme-select', `${product}-${size}-menu-${lang}-${theme}`);
            if (product === 'anyplay-cube') assert(!requests.some(p => /volume_protection|media_display|\/display\//.test(p)));
            else assert(!requests.some(p => /\/audio\/sync|\/bt\/(status|devices|diagnostics|action|operation|settings)/.test(p)));
          }
          const route = product === 'generic' ? 'eq' : 'logs';
          await page.goto(base + route, { waitUntil: 'networkidle' });
          assert.equal(await page.locator('html').getAttribute('data-theme'), effective);
          const label = `${product}-${size}-${route}-${lang}-${theme}`, metrics = await layout(page, label);
          if (route === 'eq' && viewport.width < 768) assert(await page.locator('.eq-scroll:visible').first().evaluate(el => el.scrollWidth > el.clientWidth), 'EQ scrolling stays inside sliders');
          await page.screenshot({ path: path.join(output, `${label}.png`), fullPage: true, animations: 'disabled' });
          results.push({ product, size, lang, theme, page: route, templatePreview: route === 'eq', ...metrics });
          await menuCheck(page, 'lang-select', `${product}-${size}-${route}-menu-${lang}-${theme}`);
          assert.deepEqual(errors, [], `${product}/${size}/${lang}/${theme}: browser errors`);
        } finally { await context.close(); }
      }
    }
    console.log(`Layout checked: ${product} ${size}`);
  }
  return results;
}
async function behavior(browser, product, base) {
  const context = await browser.newContext({ viewport: viewports.mobile, colorScheme: 'light' });
  const page = await context.newPage(), errors = [], writes = [], apiWrites = [];
  page.on('pageerror', error => errors.push(error.message)); page.on('dialog', dialog => dialog.accept());
  page.on('request', request => {
    if (request.method() === 'POST') apiWrites.push({ path: new URL(request.url()).pathname, body: request.postDataJSON() });
    if (request.method() === 'POST' && request.url().endsWith('/api/device/hostname')) writes.push(request.postDataJSON());
  });
  const setState = async data => { assert((await context.request.post(base + '__test__/state', { data })).ok()); };
  const readState = async () => (await context.request.get(base + '__test__/state')).json();
  let navigation = 0;
  const open = async () => { await page.goto(base + '?qa=' + (++navigation) + '#general', { waitUntil: 'networkidle' }); await ready(page); };
  const defaultHost = `${product}-0001`;
  try {
    await open(); assert.equal(await page.locator('#theme-select').inputValue(), 'system');
    await page.emulateMedia({ colorScheme: 'dark' }); await page.waitForFunction(() => document.documentElement.dataset.theme === 'dark');
    await choose(page, 'theme-select', 'light'); await page.emulateMedia({ colorScheme: 'dark' });
    assert.equal(await page.locator('html').getAttribute('data-theme'), 'light');
    await open(); assert.equal(await page.locator('html').getAttribute('data-theme'), 'light');
    const second = await context.newPage(); await second.goto(base, { waitUntil: 'networkidle' }); await ready(second);
    await choose(second, 'theme-select', 'dark'); await page.waitForFunction(() => document.documentElement.dataset.theme === 'dark'); await second.close();
    await choose(page, 'lang-select', 'zh'); await menuCheck(page, 'theme-select', `${product}-keyboard-menu`);
    await page.locator('nav [data-tab="wifi"]').focus(); await page.keyboard.press('ArrowRight');
    assert.equal(await page.locator(`nav [data-tab="${tabsFor(product)[1]}"]`).getAttribute('aria-selected'), 'true');
    await page.keyboard.press('End'); assert.equal(await page.locator('nav [data-tab="system"]').getAttribute('aria-selected'), 'true');
    await page.keyboard.press('Home'); assert.equal(await page.locator('nav [data-tab="wifi"]').getAttribute('aria-selected'), 'true');
    await tab(page, 'general');
    assert.equal(await page.locator('#name-follow-group').isVisible(), product === 'anyplay-cube');
    if (product === 'anyplay-cube') {
      const initialName=await page.locator('#dev-name').inputValue();
      const followWrites=()=>apiWrites.filter(item=>item.path==='/api/device/name-follow').length;
      await setState({ speaker_connected:false }); await page.evaluate(()=>loadNameFollow());
      assert.equal(await page.locator('#name-follow-enabled').isChecked(),false);
      const before=followWrites();
      await page.locator('#name-follow-enabled').check();
      assert.equal(followWrites(),before,'The follow option requires explicit Save');
      await page.locator('#name-follow-save').click();
      await page.waitForFunction(()=>nameFollowState.enabled&&!nameFollowBusy);
      assert.equal(await page.locator('#dev-name').isDisabled(),true);
      assert.equal(await page.locator('#dev-name').inputValue(),initialName,'No speaker keeps the existing name');
      await setState({speaker_connected:true,speaker_name:'客厅音箱'});await page.evaluate(()=>loadNameFollow());
      assert.equal(await page.locator('#dev-name').inputValue(),'客厅音箱');
      assert.equal((await readState()).configured_hostname,defaultHost,'Following a speaker must not rename .local');
      for(const width of [320,390,1440]){
        await page.setViewportSize({width,height:844});await layout(page,`${product}-name-follow-${width}`);
        await page.screenshot({path:path.join(output,`${product}-name-follow-${width}.png`),fullPage:true});
      }
      await page.setViewportSize(viewports.mobile);
      await setState({speaker_connected:false});await page.evaluate(()=>loadNameFollow());
      assert.equal(await page.locator('#dev-name').inputValue(),'客厅音箱','Disconnect does not restore an old name');
      await page.locator('#name-follow-enabled').uncheck();await page.locator('#name-follow-save').click();
      await page.waitForFunction(()=>!nameFollowState.enabled&&!nameFollowBusy);
      assert.equal(await page.locator('#dev-name').isEnabled(),true);
      await page.locator('#dev-name').fill('Desk');
      assert.equal(await page.locator('#name-follow-enabled').isDisabled(),true,'An unsaved manual name cannot be overwritten by enabling follow');
      await page.locator('#name-save').click();
      await page.waitForFunction(()=>!document.getElementById('manual-name-section').hasAttribute('data-unsaved'));
      await setState({name_follow_error:true});await page.locator('#name-follow-enabled').check();
      await page.locator('#name-follow-save').click();
      await page.waitForFunction(()=>document.getElementById('name-follow-msg').querySelector('.err')&&!nameFollowBusy);
      assert.equal(await page.locator('#name-follow-enabled').isChecked(),true,'Failed save preserves the draft');
      await page.evaluate(()=>loadNameFollow());
      assert.equal(await page.locator('#name-follow-enabled').isChecked(),true,'Polling does not erase the draft');
      assert.equal((await readState()).name_follow,false);
      await setState({name_follow_error:false,speaker_connected:true,speaker_name:'Bedroom Speaker'});
      await page.locator('#name-follow-save').click();await page.waitForFunction(()=>nameFollowState.enabled&&!nameFollowBusy);
      assert.equal(await page.locator('#dev-name').inputValue(),'Bedroom Speaker');
      await open();assert.equal(await page.locator('#name-follow-enabled').isChecked(),true,'Reload keeps the device preference');
      await page.locator('#name-follow-enabled').uncheck();await page.locator('#name-follow-save').click();
      await page.waitForFunction(()=>!nameFollowState.enabled&&!nameFollowBusy);
    } else {
      assert(!apiWrites.some(item=>item.path==='/api/device/name-follow'));
      assert.equal((await context.request.get(base+'api/device/name-follow')).status(),404);
    }
    await page.locator('#hostname-input').fill('temporary-edit');
    await page.locator('nav [data-tab="audio"]').click();
    await page.locator('#hostname-dialog[open]').waitFor();
    await page.locator('#hostname-dialog-cancel').click();
    assert.equal(await page.locator('nav [data-tab="general"]').getAttribute('aria-selected'), 'true', 'Keep editing stays on the page');
    assert.equal(await page.locator('#hostname-input').inputValue(), 'temporary-edit');
    assert.equal(writes.length, 0, 'Navigation never saves edits');
    await page.locator('nav [data-tab="audio"]').click();
    await page.locator('#hostname-dialog-confirm').click();
    await page.waitForFunction(() => document.getElementById('tab-audio').getAttribute('aria-selected') === 'true');
    assert.equal(await page.locator('#hostname-input').inputValue(), defaultHost, 'Discard restores saved value');
    assert.equal(await page.locator('#hostname-card').getAttribute('data-unsaved'), null);
    await tab(page, 'general');
    let releaseBrightness;
    const heldBrightness = new Promise(resolve => { releaseBrightness = resolve; });
    await page.route('**/api/led/brightness', async route => {
      if (route.request().method() === 'POST') await heldBrightness;
      await route.continue();
    });
    try {
      await page.locator('#led-brightness').focus(); await page.keyboard.press('End');
      assert.equal(await page.locator('#led-brightness').inputValue(), '255');
      await Promise.all([page.waitForRequest(request => request.url().endsWith('/api/led/brightness') && request.method() === 'POST'),
        page.locator('[onclick="saveBrightness()"]').click()]);
      await page.locator('nav [data-tab="audio"]').click();
      assert.equal(await page.locator('nav [data-tab="general"]').getAttribute('aria-selected'), 'true', 'Stay on page during an in-flight save');
      assert.equal(await page.locator('#hostname-dialog[open]').count(), 0, 'Do not offer discard for a pending write');
      assert.equal(await page.locator('#led-brightness').inputValue(), '255', 'Pending write keeps requested value');
      const response = page.waitForResponse(reply => reply.url().endsWith('/api/led/brightness') && reply.request().method() === 'POST');
      releaseBrightness(); await response;
      await page.waitForFunction(() => !document.getElementById('indicator-card').hasAttribute('data-saving'));
      assert.equal(await page.locator('#led-brightness').inputValue(), '255');
      assert.equal(await page.locator('#indicator-card').getAttribute('data-unsaved'), null, 'Successful pending save captures new snapshot');
    } finally { releaseBrightness(); await page.unroute('**/api/led/brightness'); }
    const beforeRetryWrites = apiWrites.length;
    await page.route('**/api/led/brightness', route => route.fulfill({ status: 503, contentType: 'application/json', body: '{"success":false}' }));
    await page.evaluate(() => loadBrightness());
    assert.equal(await page.locator('#indicator-card').isVisible(), true, 'A failed read must not hide a supported feature');
    assert.equal(await page.locator('#led-brightness').isDisabled(), true);
    assert.equal(await page.locator('[onclick="saveBrightness()"]').isDisabled(), true);
    await page.unroute('**/api/led/brightness');
    await page.locator('#brightness-msg button').click();
    await page.waitForFunction(() => !document.getElementById('led-brightness').disabled);
    assert.equal(await page.locator('#led-brightness').inputValue(), '255', 'Retry reads the saved setting');
    assert.equal(apiWrites.length, beforeRetryWrites, 'Read retry does not write a default');
    if (product === 'dspbox-pro') {
      const count = route => apiWrites.filter(entry => entry.path === route).length;
      let before = count('/api/display/sleep');
      await choose(page, 'display-sleep-standby', '180');
      await delay(50);
      assert.equal(count('/api/display/sleep'), before, 'Changing screen timeout must wait for Save');
      await Promise.all([page.waitForResponse(response => response.url().endsWith('/api/display/sleep') && response.request().method() === 'POST'),
        page.locator('[onclick="saveDisplaySleep()"]').click()]);
      assert.equal(count('/api/display/sleep'), before + 1);
      assert.deepEqual(apiWrites.filter(entry => entry.path === '/api/display/sleep').at(-1).body, { standby: 180, playing: -1 });
      await page.locator('#bt-body > summary').click();
      before = count('/api/bt/media_display');
      await page.locator('#bt-media-display').uncheck();
      await delay(50);
      assert.equal(count('/api/bt/media_display'), before, 'Changing screen checkbox must wait for Save');
      await Promise.all([page.waitForResponse(response => response.url().endsWith('/api/bt/media_display') && response.request().method() === 'POST'),
        page.locator('[onclick="saveBtMediaDisplay()"]').click()]);
      assert.equal(count('/api/bt/media_display'), before + 1);
      assert.deepEqual(apiWrites.filter(entry => entry.path === '/api/bt/media_display').at(-1).body, { enabled: false });
      await page.locator('#bt-body > summary').click();
    }
    assert.equal(await page.locator('#hostname-save').isDisabled(), true, 'Unchanged hostname cannot be submitted');
    assert.equal(await page.locator('#hostname-card input').count(), 1, 'Local access only has one editor');
    assert.equal(await page.locator('#hostname-card input[readonly]').count(), 0);
    assert.equal(await page.locator('#hostname-rules').isVisible(), false, 'Rules appear only with invalid input');
    for (const value of ['-bad', 'bad.local', '设备', 'x'.repeat(32)]) {
      await page.locator('#hostname-input').fill(value);
      if (!(await page.locator('#hostname-save').isDisabled())) await page.locator('#hostname-save').click();
      assert.equal(writes.length, 0, 'Invalid input must not write');
    }
    await page.locator('#hostname-input').fill('Living-Room'); await page.locator('#hostname-save').click();
    await page.locator('#hostname-dialog[open]').waitFor();
    assert((await page.locator('#hostname-dialog').innerText()).includes('修改后将无法通过产品标签上的二维码扫码进入'));
    assert((await page.locator('#hostname-dialog').innerText()).includes('http://living-room.local/'));
    assert.equal(await page.evaluate(() => document.activeElement.id), 'hostname-dialog-cancel');
    await page.keyboard.press('Tab'); assert.equal(await page.evaluate(() => document.activeElement.id), 'hostname-dialog-confirm');
    await page.screenshot({ path: path.join(output, `${product}-hostname-warning.png`), fullPage: false });
    await page.keyboard.press('Escape'); await page.locator('#hostname-dialog[open]').waitFor({ state: 'hidden' });
    assert.equal(writes.length, 0, 'Escape cancels without write'); assert.equal(await page.evaluate(() => document.activeElement.id), 'hostname-save');
    await page.locator('#hostname-save').click(); await page.locator('#hostname-dialog-cancel').click(); assert.equal(writes.length, 0, 'Cancel does not write');
    await page.locator('#hostname-save').click(); await page.locator('#hostname-dialog-confirm').click();
    await page.waitForFunction(() => !document.getElementById('hostname-pending').hidden);
    assert.equal(await page.locator('#hostname-pending button').isEnabled(), true, 'Pending hostname must offer an enabled Restart action');
    assert.deepEqual(writes.at(-1), { hostname: 'living-room' });
    assert.equal((await readState()).active_hostname, defaultHost, 'Saving does not restart');
    assert.equal((await readState()).configured_hostname, 'living-room');
    await page.screenshot({ path: path.join(output, `${product}-hostname-pending.png`), fullPage: true });
    await open(); assert.equal(await page.locator('#hostname-input').inputValue(), 'living-room');
    await page.locator('#hostname-input').fill('unsaved-name'); await page.evaluate(() => loadInfo());
    assert.equal(await page.locator('#hostname-input').inputValue(), 'unsaved-name');
    await setState({ hostname_error: true }); await page.locator('#hostname-save').click(); await page.locator('#hostname-dialog-confirm').click();
    await page.locator('#hostname-msg').filter({ hasText: '失败' }).waitFor();
    assert(!(await page.locator('#hostname-msg').innerText()).includes('NVS'), 'No internal error in normal UI');
    assert.equal((await readState()).configured_hostname, 'living-room'); assert.equal(await page.locator('#hostname-input').inputValue(), 'unsaved-name');
    await setState({ hostname_error: false }); await context.request.get(base + 'api/system/restart'); await open();
    assert.equal((await readState()).active_hostname, 'living-room'); assert.equal(await page.locator('#hostname-pending').isVisible(), false);
    await page.locator('#hostname-reset').click(); await page.locator('#hostname-dialog-cancel').click();
    assert.equal((await readState()).configured_hostname, 'living-room');
    await page.locator('#hostname-reset').click(); assert(!(await page.locator('#hostname-dialog').innerText()).includes('修改后将无法通过产品标签上的二维码扫码进入'));
    await page.locator('#hostname-dialog-confirm').click();
    await page.waitForFunction(expected => document.getElementById('hostname-input').value === expected, defaultHost);
    assert.deepEqual(writes.at(-1), { reset: true }); await context.request.get(base + 'api/system/restart'); await open();
    assert.equal((await readState()).active_hostname, defaultHost);
    await page.locator('#dev-name').fill('My renamed speaker'); await page.evaluate(() => saveName());
    assert.equal((await readState()).configured_hostname, defaultHost, 'AirPlay name is independent');
    await setState({ active_hostname: defaultHost + '-2', hostname_conflict: true }); await page.evaluate(() => loadInfo());
    assert.equal(await page.locator('#hostname-conflict').isVisible(), true);
    assert((await page.locator('#hostname-conflict').innerText()).includes(defaultHost + '-2'), 'Conflict feedback shows actual name');
    assert.equal(await page.locator('#hostname-pending').isVisible(), false);
    await setState({ mdns_available: false }); await page.evaluate(() => loadInfo()); assert.equal(await page.locator('#hostname-unavailable').isVisible(), true);
    await setState({ device_name: 'Long-name-'.repeat(7), wifi_ssid: 'Network-with-a-very-long-name-123', active_hostname: 'a'.repeat(31),
      configured_hostname: 'a'.repeat(31), boot_hostname: 'a'.repeat(31), mdns_available: true, hostname_conflict: false });
    await open(); await layout(page, `${product}-long-address`); await tab(page, 'system');
    await page.locator('#fw-file').setInputFiles({ name: 'firmware-'.repeat(10) + '.bin', mimeType: 'application/octet-stream', buffer: Buffer.from('preview') });
    await layout(page, `${product}-long-firmware-name`);
    await setState({ configured_hostname: defaultHost, active_hostname: defaultHost, boot_hostname: defaultHost, manifest: { webui_schema: 1 } });
    await page.goto(base, { waitUntil: 'networkidle' }); assert.equal(await page.locator('#assets-msg').isVisible(), true);
    assert.equal(await page.locator('#hostname-save').isDisabled(), true); assert.equal(await page.locator('#bt-card').evaluate(el => el.hidden), true);
    await setState({ manifest: { product_id: 'different-product' } }); await page.reload({ waitUntil: 'networkidle' }); assert.equal(await page.locator('#hostname-save').isDisabled(), true);
    await setState({ manifest: {} });
    await page.route('**/ui.js', route => route.fulfill({ status: 404, contentType: 'text/plain', body: 'Not found' }));
    await page.route('**/brand.js', async route => { const response = await route.fetch(); await route.fulfill({ response, body: (await response.text()).replace(/"webui_schema":\s*3/, '"webui_schema":1') }); });
    await page.goto(base, { waitUntil: 'networkidle' });
    assert.equal(await page.locator('#assets-msg').isVisible(), true); assert.equal(await page.locator('#hostname-save').isDisabled(), true); assert.equal(await page.locator('#theme-select').isDisabled(), true);
    await page.locator('#lang-select').selectOption('en', { force: true }); assert.equal(await page.locator('html').getAttribute('lang'), 'en', 'Base page remains usable without shared script');
    await page.unroute('**/ui.js'); await page.unroute('**/brand.js'); assert.deepEqual(errors, [], `${product}: behavior errors`);
    assert.equal((await context.request.get(base + 'eq')).status(), product === 'anyplay-cube' ? 200 : 404);
    assert.equal((await context.request.get(base + 'api/eq')).status(), 404);
    const blocked = await browser.newContext({ viewport: viewports.mobile, colorScheme: 'dark' });
    await blocked.addInitScript(() => { Storage.prototype.getItem = Storage.prototype.setItem = () => { throw new DOMException('Storage denied', 'SecurityError'); }; });
    const restricted = await blocked.newPage(), blockedErrors = []; restricted.on('pageerror', error => blockedErrors.push(error.message));
    await restricted.goto(base, { waitUntil: 'networkidle' }); await ready(restricted);
    await choose(restricted, 'lang-select', 'en'); await choose(restricted, 'theme-select', 'light');
    assert.equal(await restricted.locator('html').getAttribute('lang'), 'en'); assert.equal(await restricted.locator('html').getAttribute('data-theme'), 'light');
    await layout(restricted, `${product}-storage-disabled`); assert.deepEqual(blockedErrors, []); await blocked.close();
    return { product, hostnameWrites: writes.length, errors, storageBlockedErrors: blockedErrors, themes: true, customMenus: true,
      confirmation: true, restart: true, restore: true, mismatch: true, equalizerIsolated: true };
  } finally { await context.close(); }
}
(async () => {
  const browser = await chromium.launch({ headless: true });
  const report = { generatedAt: new Date().toISOString(), simulated: true, layouts: [], behaviors: [],
    note: 'Generic EQ is template coverage only. Fixtures do not validate physical mDNS, audio, serial flashing or soft keyboards.' };
  try {
    for (const [index, product] of ['anyplay-cube', 'dspbox-pro', 'generic'].entries()) {
      if (behaviorOnly && product === 'generic') continue;
      const port = 8875 + index, base = `http://127.0.0.1:${port}/`, server = await preview(product, port);
      try {
        if (!behaviorOnly) report.layouts.push(...await layoutMatrix(browser, product, base));
        if (product !== 'generic') { report.behaviors.push(await behavior(browser, product, base)); console.log(`Behavior checked: ${product}`); }
      } finally { server.kill(); await delay(100); }
    }
    const reportName = behaviorOnly ? 'behavior-results.json' : quick ? 'quick-results.json' : 'browser-results.json';
    fs.writeFileSync(path.join(output, reportName), JSON.stringify(report, null, 2));
    console.log(`Browser QA passed: ${report.layouts.length} layouts and ${report.behaviors.length} product suites. ${output}`);
  } finally { await browser.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
