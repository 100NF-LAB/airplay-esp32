/* Run with node tests/test_product_webui.cjs; no third-party dependencies. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const root = path.join(__dirname, '../data/www');
const html = fs.readFileSync(path.join(root, 'index.html'), 'utf8');
assert(!/\?{3,}/.test(fs.readFileSync(path.join(root, 'lang.js'), 'utf8')),
  'Translation text must survive UTF-8 source generation');
const inlineScripts = text => [...text.matchAll(/<script(?:\s[^>]*)?>([\s\S]*?)<\/script>/g)].map(m => m[1]);
for (const name of fs.readdirSync(root)) {
  const text = fs.readFileSync(path.join(root, name), 'utf8');
  const scripts = name.endsWith('.js') ? [text] : name.endsWith('.html') ? inlineScripts(text) : [];
  for (const source of scripts) new vm.Script(source, { filename: name });
}
const ids = [...html.matchAll(/\bid=['"]([^'"]+)['"]/g)].map(m => m[1]);
assert.equal(new Set(ids).size, ids.length, 'Shared HTML IDs must be unique');
const translations = vm.createContext({ document: { addEventListener() {}, createElement() { return {}; }, head: { appendChild() {} } }, localStorage: { getItem() { return null; } } });
translations.window = translations;
vm.runInContext(fs.readFileSync(path.join(root, 'lang.js'), 'utf8'), translations);
assert.deepEqual(Object.keys(translations.I18N.zh).sort(), Object.keys(translations.I18N.en).sort(), 'Both languages have the same keys');
for (const page of ['index.html','logs.html','eq.html']) {
  const markup=fs.readFileSync(path.join(root,page),'utf8');
  for (const match of markup.matchAll(/data-i18n(?:-placeholder|-aria-label|-title)?=['"]([^'"]+)['"]/g)) {
    for (const language of ['zh','en']) assert.equal(typeof translations.I18N[language][match[1]],'string',`${page}: untranslated ${language} ${match[1]}`);
  }
}

class Element {
  constructor() {
    this.children = []; this.style = {}; this.value = ''; this.hidden = false;
    this.dataset = {}; this.attributes = {};
    this.options = Array.from({ length: 4 }, () => ({})); this.files = [];
    this.classList = { toggle() {}, remove() {}, add() {} };
  }
  set textContent(value) { this.text = String(value); this.children = []; }
  get textContent() { return this.text || this.children.map(c => c.textContent).join(''); }
  set innerHTML(value) { this.text = value; this.children = []; }
  append(...nodes) { this.children.push(...nodes); }
  appendChild(node) { this.children.push(node); return node; }
  replaceChildren(...nodes) { this.text = ''; this.children = nodes; }
  setAttribute(key, value) { this.attributes[key] = value; }
  removeAttribute(key) { delete this.attributes[key]; }
  addEventListener() {} getAttribute(key) { return this.attributes[key] || ''; }
  focus() {} select() {} setSelectionRange() {}
  querySelector() { return new Element(); } checkValidity() { return true; }
}

async function verifyProduct(product, capabilities) {
  const displayName = product === 'anyplay-cube' ? 'ANYPLAY Cube' : product === 'dspbox-pro' ? 'DSPBOX Pro' : 'AirPlay Receiver';
  const elements = new Map(ids.map(id => [id, new Element()]));
  const requests = [], scripts = [], timers = [];
  let otaError = false;
  let airplayError = false, buttonError = false;
  const buttonState={success:true,single_click:'mute_toggle',double_click:'lights_toggle',long_press:'bt_reconnect'};
  const airplayState = {success:true,icon:'homepod_mini',model:'AudioAccessory5,1',name:product==='anyplay-cube'?'⚠️ My speaker':'My speaker',advertised:true,
    ...(product==='anyplay-cube'?{disconnected_warning:true,battery_warning:true,battery_warning_level:'warning'}:{})};
  let assetOverride = {};
  const document = {
    hidden: false, title: '', documentElement: new Element(), body: new Element(),
    getElementById(id) { assert(elements.has(id), `Missing ${id}`); return elements.get(id); },
    createElement() { return new Element(); }, querySelectorAll() { return []; }, addEventListener() {},
    head: { appendChild(script) {
      if (!script.src) return;
      scripts.push(script.src);
      assert.equal(product, 'anyplay-cube', 'Only ANYPLAY Cube may request its script');
      vm.runInContext(fs.readFileSync(path.join(root, script.src.slice(1)), 'utf8'), context);
      script.onload();
    } },
  };
  const context = vm.createContext({
    document, console, Map, Date, Number, String, Math, JSON, AbortController,
    location: { hash: '#wifi' }, history: { replaceState() {} },
    performance: { now: () => 1000 }, cur: 'en',
    localStorage: { getItem: () => null, setItem() {} }, navigator: {},
    matchMedia: () => ({ matches: false, addEventListener() {} }),
    PRODUCT_ID: product, PRODUCT_CAPABILITIES: capabilities,
    DEVICE_MODEL_DISP: displayName, FIRMWARE_VERSION: '1.2.3', UPSTREAM_VERSION: '0.99', WEBUI_SCHEMA: 3,
    setTimeout(fn, delay) { timers.push({ fn, delay }); return timers.length; },
    clearTimeout() {}, setInterval() {}, addEventListener() {}, confirm: () => true,
    t: key => key,
    fetch: async (url, options) => {
      assert(new Set(['/product-manifest.json', '/api/system/info', '/api/led/brightness',
        '/api/audio/channel', '/api/audio/dual', '/api/audio/sync', '/api/audio/calibration', '/api/bt/status',
        '/api/audio/volume_protection', '/api/display/sleep', '/api/display/title_mode',
        '/api/bt/media_display', '/api/ota/update', '/api/device/name-follow', '/api/device/button', '/api/device/airplay', '/api/bt/devices?type=discovered', '/api/bt/devices?type=bonded']).has(url), `Unexpected API: ${url}`);
      requests.push({ url, options });
      let data = { success: true };
      if (url === '/product-manifest.json') data = {
        product_id: product, product_version: '1.2.3', upstream_version: '0.99',
        webui_schema: 3, ...assetOverride,
      };
      if (url === '/api/system/info') data.info = {
        product_id: product, capabilities, device_name: 'My speaker',
        device_model_disp: displayName, firmware_version: '1.2.3', airplay_version: '0.99',
        free_heap: 100000, uptime_s: 120, reset_reason: 'poweron',
        dual_supported: product === 'generic',
        network_access: { default_hostname: product + '-0001', configured_hostname: product + '-0001',
          active_hostname: product + '-0001', restart_required: false, mdns_available: true, hostname_conflict: false },
      };
      if (url === '/api/audio/channel') Object.assign(data, { mode: 0, dsp: false });
      if (url === '/api/audio/sync') Object.assign(data, { offset_ms: -200 });
      if (url === '/api/led/brightness') Object.assign(data, { brightness: 255, indicator_brightness: 38 });
      if (url === '/api/audio/calibration') Object.assign(data, { state: 'idle', active: false });
      if (url === '/api/device/name-follow') Object.assign(data, { enabled: false, name: 'My speaker', connected: false, speaker_name: null, synced: false, advertised: true });
      if(url==='/api/device/button'){if(options&&options.method==='POST'&&!buttonError)Object.assign(buttonState,JSON.parse(options.body));Object.assign(data,buttonState);}
      if (url === '/api/device/airplay') {
        if (options&&options.method==='POST'&&!airplayError) Object.assign(airplayState,JSON.parse(options.body));
        Object.assign(data,airplayState);
      }
      if (url === '/api/bt/status') Object.assign(data, { enabled: true, online: false, settings: {} });
      if (url === '/api/audio/volume_protection') Object.assign(data, { percent: 70 });
      if (url === '/api/display/sleep') Object.assign(data, { standby: 60, playing: -1 });
      if (url === '/api/display/title_mode') Object.assign(data, { mode: 'model' });
      return { ok: !(buttonError&&url==='/api/device/button')&&!(otaError && url === '/api/ota/update')&&!(airplayError&&url==='/api/device/airplay'), status: otaError ? 400 : 200,
        json: async () => data, text: async () => 'Firmware belongs to another product' };
    },
  });
  context.window = context;
  vm.runInContext(fs.readFileSync(path.join(root, 'ui.js'), 'utf8'), context);
  for (const script of inlineScripts(html)) vm.runInContext(script, context);
  await context.onload();
  // The independently loaded module queues polling rather than monopolizing load.
  if (product === 'anyplay-cube') await context.btPoll();
  const urls = requests.map(r => r.url);
  const dspOnly = /^\/api\/(display\/|audio\/volume_protection|bt\/media_display)/;
  const anyOnly = /^\/api\/(audio\/sync|bt\/(status|devices|diagnostics|settings|action|operation))/;
  assert.equal(urls.some(u => anyOnly.test(u)), product === 'anyplay-cube');
  assert.equal(urls.some(u => dspOnly.test(u)), product === 'dspbox-pro');
  assert.equal(scripts.length, product === 'anyplay-cube' ? 1 : 0);
  assert.equal(elements.get('button-card').hidden,product!=='anyplay-cube');
  assert.equal(urls.includes('/api/device/button'),product==='anyplay-cube');
  if(product==='anyplay-cube'){
    assert.equal(elements.get('button-single').value,'mute_toggle');
    assert.equal(elements.get('button-double').value,'lights_toggle');
    assert.equal(elements.get('button-long').value,'bt_reconnect');
    elements.get('button-single').value='next_track';
    buttonError=true; await context.saveButtonMapping();
    assert.equal(elements.get('button-single').value,'next_track');
    assert.equal(buttonState.single_click,'mute_toggle');
    buttonError=false; await context.saveButtonMapping();
    assert.equal(buttonState.single_click,'next_track');
    await context.restoreButtonMapping();assert.equal(buttonState.single_click,'mute_toggle');
    assert.equal(buttonState.double_click,'lights_toggle');assert.equal(buttonState.long_press,'bt_reconnect');
    buttonError=true;await context.loadButtonMapping();assert.equal(elements.get('button-msg').children.at(-1).textContent,'btn_retry');
    buttonError=false;await context.loadButtonMapping();assert.equal(elements.get('button-save').disabled,false);
  }
  assert.equal(elements.get('bt-card').hidden, product !== 'anyplay-cube');
  assert.equal(elements.get('tab-bt').hidden, product !== 'anyplay-cube');
  assert.equal(elements.get('cube-codec-card').hidden, product !== 'anyplay-cube');
  assert.equal(elements.get('cube-volume-card').hidden, product !== 'anyplay-cube');
  assert.equal(elements.get('cube-keep-awake-card').hidden, product !== 'anyplay-cube');
  assert.equal(elements.get('airplay-identity-card').hidden, product === 'generic');
  assert.equal(elements.get('airplay-warning-section').hidden, product !== 'anyplay-cube');
  assert.equal(urls.includes('/api/device/airplay'),product!=='generic');
  assert.equal(elements.get('name-follow-group').hidden, product !== 'anyplay-cube');
  assert.equal(elements.get('indicator-brightness-group').hidden, product !== 'anyplay-cube');
  assert.equal(elements.get('led-brightness').value, 255);
  if (product === 'anyplay-cube') {
    assert.equal(elements.get('indicator-brightness').value, 38);
    assert.equal(elements.get('indicator-pct').textContent, '15%');
    assert.equal(elements.get('led-brightness-label').textContent, 'lbl_logo_brightness');
    elements.get('indicator-brightness').value = '128';
    await context.saveIndicatorBrightness();
    assert.equal(JSON.parse(requests.at(-1).options.body).indicator_brightness, 128);
    assert.equal(elements.get('led-brightness').value, 255);
  }
  assert.equal(urls.includes('/api/device/name-follow'), product === 'anyplay-cube');
  if(product!=='generic'){
    assert.equal(elements.get('airplay-icon').value,'homepod_mini');
    assert.equal(elements.get('airplay-current-name').textContent,product==='anyplay-cube'?'⚠️ My speaker':'My speaker');
    assert.equal(elements.get('dev-name').value,'My speaker','Runtime warning prefix must not enter the editable base name');
    elements.get('airplay-icon-section').dataset.unsaved='';
    elements.get('airplay-icon').value='speaker';
    await context.loadAirplayIdentity();
    assert.equal(elements.get('airplay-icon').value,'speaker','Polling preserves an unsaved icon selection');
    airplayError=true;
    await context.saveAirplayIcon();
    assert.equal(elements.get('airplay-icon').value,'speaker','Failed save preserves the icon draft');
    assert.equal(airplayState.icon,'homepod_mini');
    airplayError=false;
    await context.saveAirplayIcon();
    assert.deepEqual(JSON.parse(requests.at(-1).options.body),{icon:'speaker'});
    assert.equal(airplayState.icon,'speaker');
    if(product==='anyplay-cube'){
      assert.equal(elements.get('airplay-disconnected-warning').checked,true);
      assert.equal(elements.get('airplay-battery-warning').checked,true);
      assert.equal(elements.get('airplay-battery-warning-level').value,'warning');
      elements.get('airplay-warning-section').dataset.unsaved='';
      elements.get('airplay-battery-warning').checked=false;
      elements.get('airplay-battery-warning-level').value='critical';
      await context.loadAirplayIdentity();
      assert.equal(elements.get('airplay-battery-warning').checked,false,'Polling preserves unsaved warning settings');
      assert.equal(elements.get('airplay-battery-warning-level').disabled,true);
      await context.saveAirplayWarnings();
      assert.deepEqual(JSON.parse(requests.at(-1).options.body),{disconnected_warning:true,battery_warning:false,battery_warning_level:'critical'});
      assert.equal(airplayState.icon,'speaker','Warning save does not overwrite icon');
      assert.equal(elements.get('bt-keep-awake').checked,false);
    }
    context.airplayIdentityState=null;
    airplayError=true;
    await context.loadAirplayIdentity();
    assert.equal(elements.get('airplay-icon').disabled,true,'Failed initial read must not enable saving markup defaults');
    assert.equal(elements.get('airplay-icon-msg').children.at(-1).getAttribute('data-i18n'),'btn_retry');
    airplayError=false;
    await context.loadAirplayIdentity();
    assert.equal(elements.get('airplay-icon').disabled,false);
  }
  assert.equal(elements.get('volume-protection-card').hidden, product !== 'dspbox-pro');
  assert.equal(elements.get('display-sleep-group').hidden, product !== 'dspbox-pro');
  assert.equal(elements.get('chan-group').style.display, product === 'dspbox-pro' ? 'none' : '');
  assert.equal(urls.includes('/api/audio/dual'), product === 'generic');
  assert.equal(elements.get('info-build').textContent, '1.2.3');
  assert.equal(elements.get('info-airplay').textContent, '0.99');
  assert.equal(elements.get('app-title').textContent, displayName);
  // An HTTP 400 must show the rejection and allow a corrected upload.
  otaError = true;
  elements.get('fw-file').files = [{ name: 'wrong-product.bin' }];
  await context.startOTA();
  assert.equal(elements.get('ota-msg').textContent, 'msg_ota_rejected');
  assert.equal(elements.get('ota-btn').disabled, false);
  if (product !== 'generic') {
    // App-only OTA retains compatible resources from an earlier release.
    assetOverride = { product_version: '1.2.2' };
    assert.equal(await context.verifyProductAssets(), true);
    assert.equal(elements.get('assets-version-msg').hidden, false);
    assetOverride = { product_id: 'another-product' };
    assert.equal(await context.verifyProductAssets(), false);
    assert.equal(elements.get('assets-msg').hidden, false);
    assetOverride = { webui_schema: 1 };
    assert.equal(await context.verifyProductAssets(), false);
    assetOverride = { webui_schema: undefined };
    assert.equal(await context.verifyProductAssets(), false);
  }
  if (product === 'anyplay-cube') {
    assert.equal(context.btState('connected'), 'Connected');
    context.cur = 'zh';
    assert.equal(context.btState('connected'), '已连接');
  }
}

(async () => {
  await verifyProduct('anyplay-cube', { bt_transmitter: true, audio_sync: true, name_follow: true, airplay_identity: true, button: true });
  await verifyProduct('dspbox-pro', { bp1048: true, display: true, volume_protection: true, airplay_identity: true });
  await verifyProduct('generic', {});
  console.log('Product WebUI passed: capability isolation, upstream controls, identity, bilingual Bluetooth and rejected OTA.');
})().catch(error => { console.error(error); process.exitCode = 1; });
