(function () {
  'use strict';
  var caps = {}, states = {}, epochs = {time:0, night:0, output:0};
  var loading = {}, busy = {}, zones = [], zoneAttempted = false, clockAt = 0;
  function el(id) { return document.getElementById(id); }
  function changed(id) { var node=el(id);return node && ('unsaved' in node.dataset || node.dataset.saving); }
  function now() { return performance.now(); }
  function notice(id, key, kind) { el(id).dataset.featureMessageKey=key;msg(id, t(key), kind || 'err'); }
  async function request(url, body) {
    var controller = new AbortController(), timer = setTimeout(function(){controller.abort();}, 8000);
    try {
      var options = {cache:'no-store', signal:controller.signal};
      if (body !== undefined) Object.assign(options, {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
      var response = await fetch(url, options), data = await response.json();
      if (!response.ok || !data || data.success !== true) throw new Error('Request failed');
      return data;
    } finally { clearTimeout(timer); }
  }
  function enable(id) {
    el(id).querySelectorAll('input,select,button').forEach(function(control){control.disabled=false;});
    if (window.refreshSelectControls) window.refreshSelectControls();
  }
  function remember(id) { markSettingsSaved(el(id).querySelector('input,select')); }
  function clock() {
    var state=states.time, value=t('time_unsynced');
    if (state && state.trusted && Number.isFinite(state.unix_time)) {
      var date = new Date((state.unix_time+(now()-clockAt)/1000)*1000);
      var displayZone=state.timezone || 'UTC';
      // Display the firmware's pinned civil-time rules, even when the browser
      // ships a different IANA database. Polling refreshes DST transitions.
      if(state.timezone && typeof state.local_time==='string' && /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}/.test(state.local_time)) {
        date=new Date(Date.parse(state.local_time.slice(0,19)+'Z')+now()-clockAt);
        displayZone='UTC';
      }
      try {
        value = new Intl.DateTimeFormat(getLang()==='zh'?'zh-CN':'en-GB', {
          timeZone:displayZone,year:'numeric',month:'2-digit',day:'2-digit',
          hour:'2-digit',minute:'2-digit',second:'2-digit',hour12:false
        }).format(date);
        if (!state.timezone) value += ' UTC';
      } catch (error) { value = date.toISOString().replace('T',' ').slice(0,19)+' UTC'; }
    }
    el('device-clock').textContent=value;
  }
  function renderTime(state, replace) {
    if(states.time!==state)clockAt=now();states.time=state;clock();
    var key=!state.timezone?'time_zone_needed':state.syncing?'time_syncing':!state.network_connected?'time_offline':state.last_error?'time_retry':state.trusted?'time_synced':'time_unsynced';
    el('time-status').textContent=t(key);
    if (replace || !changed('timezone-section')) {
      el('timezone-select').value=state.timezone || '';
      if (zones.length) enable('timezone-section');
      remember('timezone-section');
    }
    el('time-sync').disabled=busy.sync || state.syncing || !state.network_connected;
    if (window.refreshSelectControls) window.refreshSelectControls();
  }
  function renderNight(state, replace) {
    states.night=state;
    if (replace || !changed('night-card')) {
      el('night-enabled').checked=state.enabled;el('night-start').value=state.start;el('night-end').value=state.end;
      el('night-volume').value=state.volume_limit;el('night-led').value=state.led_limit;
      el('night-volume-value').textContent=state.volume_limit+'%';el('night-led-value').textContent=state.led_limit+'%';
      enable('night-card');remember('night-card');
    }
    el('night-status').textContent=t(!state.enabled?'night_off':state.waiting_for_time?'night_waiting':state.active?'night_active':'night_scheduled');
  }
  function renderOutput(state, replace) {
    states.output=state;
    if (replace || !changed('usb-output-card')) {
      el('usb-auto').checked=state.auto_usb;enable('usb-output-card');remember('usb-output-card');
    }
    el('output-active').textContent=t(state.transitioning?'output_switching':state.active_output==='usb'?'output_usb':'output_bluetooth');
    var usb=state.usb || {}, text=usb.name || '';
    if (usb.rate) text+=(text?' · ':'')+(usb.rate/1000)+' kHz';
    el('output-device').hidden=!text;el('output-device').textContent=text;
    el('output-error').hidden=!(usb.error || usb.connected && !usb.compatible);
    el('output-error').textContent=t(usb.error==='stop_failed'||usb.error==='device_faulted'?'output_reconnect':usb.connected&&!usb.compatible?'output_incompatible':'output_failed');
  }
  var routes = {time:'/api/system/time',night:'/api/device/night-mode',output:'/api/audio/output'};
  var renderers = {time:renderTime,night:renderNight,output:renderOutput};
  var messageIds = {time:'time-msg',night:'night-msg',output:'output-msg'};
  function payload(type, data) { return type==='output' ? data.output || data : data[type]; }
  function validate(type, state) {
    if(!state || type==='time' && typeof state.trusted!=='boolean' ||
        type==='night' && typeof state.enabled!=='boolean' || type==='output' && typeof state.auto_usb!=='boolean') throw new Error('Invalid state');
    return state;
  }
  async function load(type) {
    if(loading[type] || busy[type])return;
    loading[type]=true;var epoch=epochs[type];
    try {
      var data=await request(routes[type]);
      if(epoch!==epochs[type])return;
      renderers[type](validate(type,payload(type,data)),false);
      if(type==='time' && zones.length && !zoneAttempted && !states.time.timezone)initializeTimezone();
      if(el(messageIds[type]).dataset.loadError){el(messageIds[type]).replaceChildren();delete el(messageIds[type]).dataset.loadError;}
      if(type==='time'&&!states.time.syncing&&states.time.trusted&&el('time-msg').dataset.featureMessageKey==='time_syncing')notice('time-msg','time_synced','ok');
    } catch(error) {
      if(epoch!==epochs[type])return;
      notice(messageIds[type],'msg_load_failed');el(messageIds[type]).dataset.loadError='true';
      var button=document.createElement('button');button.className='btn btn-secondary';button.textContent=t('btn_retry');
      button.onclick=function(){load(type);};el(messageIds[type]).appendChild(button);
    } finally {loading[type]=false;}
  }
  async function save(type, sectionId, messageId, body) {
    if(busy[type])return false;
    busy[type]=true;++epochs[type];
    var section=el(sectionId);section.dataset.saving='true';section.setAttribute('aria-busy','true');
    var controls=Array.from(section.querySelectorAll('input,select,button')).map(function(node){return {node:node,disabled:node.disabled};});
    controls.forEach(function(item){item.node.disabled=true;});
    try {
      var data=await request(routes[type],body);
      renderers[type](validate(type,payload(type,data)),true);notice(messageId,'msg_saved','ok');
      delete el(messageIds[type]).dataset.loadError;return true;
    } catch(error) {notice(messageId,'msg_error');return false;}
    finally {
      controls.forEach(function(item){item.node.disabled=item.disabled;});
      delete section.dataset.saving;section.removeAttribute('aria-busy');busy[type]=false;
      if(window.refreshSelectControls)window.refreshSelectControls();
    }
  }
  function browserZone() {
    try {return Intl.DateTimeFormat().resolvedOptions().timeZone;} catch(error) {return '';}
  }
  window.saveDeviceTimezone=async function(useCurrent) {
    if(!states.time)return;
    var zone=useCurrent?browserZone():el('timezone-select').value;
    if(!zone || zones.indexOf(zone)<0){notice('timezone-msg','timezone_unknown');return;}
    await save('time','timezone-section','timezone-msg',{timezone:zone});
  };
  window.syncDeviceTime=async function() {
    if(busy.sync)return;busy.sync=true;el('time-sync').disabled=true;++epochs.time;
    try {var data=await request('/api/system/time/sync',{});renderTime(validate('time',data.time),false);notice('time-msg','time_syncing','info');}
    catch(error){notice('time-msg','msg_error');}
    finally {busy.sync=false;if(states.time)el('time-sync').disabled=states.time.syncing || !states.time.network_connected;}
  };
  window.saveNightMode=async function() {
    if(!states.night)return;
    var start=el('night-start').value,end=el('night-end').value;
    if(!/^\d{2}:\d{2}$/.test(start)||!/^\d{2}:\d{2}$/.test(end)||start===end){notice('night-msg','night_invalid_time');return;}
    await save('night','night-card','night-msg',{enabled:el('night-enabled').checked,start:start,end:end,
      volume_limit:Number(el('night-volume').value),led_limit:Number(el('night-led').value)});
  };
  window.saveOutputSettings=async function() {
    if(states.output)await save('output','usb-output-card','output-msg',{auto_usb:el('usb-auto').checked});
  };
  async function loadZones() {
    if(loading.zones || zones.length)return;
    loading.zones=true;
    try {
    var data=await request('/api/system/time/zones');
    if(!Array.isArray(data.zones))throw new Error('Missing time zones');
    zones=data.zones.filter(function(zone){return typeof zone==='string';});
    var select=el('timezone-select');
    zones.forEach(function(zone){var option=document.createElement('option');option.value=zone;option.textContent=zone;select.appendChild(option);});
    if(states.time)renderTime(states.time,false);
    if(window.refreshThemedSelects)window.refreshThemedSelects();
    el('timezone-msg').replaceChildren();
    } finally { loading.zones=false; }
  }
  async function initializeTimezone() {
    try {await loadZones();} catch(error){notice('timezone-msg','msg_load_failed');return;}
    if(states.time && !states.time.timezone && !zoneAttempted && !changed('timezone-section') && zones.length) {
      zoneAttempted=true;var zone=browserZone();
      if(zones.indexOf(zone)>=0)await save('time','timezone-section','timezone-msg',{timezone:zone,only_if_unset:true});
    }
  }
  window.initDeviceFeatures=async function(capabilities) {
    caps=capabilities;
    el('time-card').hidden=!caps.datetime;el('night-card').hidden=!caps.night_mode;el('usb-output-card').hidden=!caps.usb_host;
    var jobs=[];
    if(caps.datetime)jobs.push((async function(){
      await load('time');
      await initializeTimezone();
    })());
    if(caps.night_mode)jobs.push(load('night'));
    if(caps.usb_host)jobs.push(load('output'));
    await Promise.all(jobs);
    setInterval(function(){if(!document.hidden){if(caps.datetime){load('time');if(!zones.length)initializeTimezone();}if(caps.night_mode)load('night');if(caps.usb_host)load('output');}},5000);
    setInterval(function(){if(caps.datetime&&!document.hidden)clock();},1000);
  };
  window.onDeviceFeaturesLangChange=function(){
    if(states.time)renderTime(states.time,false);if(states.night)renderNight(states.night,false);if(states.output)renderOutput(states.output,false);
    document.querySelectorAll('[data-feature-message-key]').forEach(function(node){var message=node.querySelector('.msg');if(message)message.textContent=t(node.dataset.featureMessageKey);});
  };
}());
