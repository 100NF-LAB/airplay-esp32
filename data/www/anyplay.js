/* Product-only controls. The loader calls initAnyPlayCube after capabilities resolve. */
var btEnglish={"未知错误":"Unknown error","尚未获取":"Not received"," 秒前":" s ago","未连接":"Disconnected","连接中":"Connecting","已连接":"Connected","断开中":"Disconnecting","已暂停":"Paused","启动中":"Starting","播放中":"Playing","等待 I2S":"Waiting for I2S","暂停中":"Pausing","故障":"Fault","操作编号缺失":"Missing operation ID","：已加入队列（":": queued (","扫描设备":"Scan devices","停止扫描":"Stop scan","连接 / 配对":"Connect / pair","断开连接":"Disconnect","删除绑定":"Remove bond","回复配对":"Reply to pairing","开始媒体":"Start media","暂停媒体":"Pause media","重试播放":"Retry playback","保存设置":"Save settings","AAC 目标码率必须是 64–256 kbps 的整数":"AAC bitrate must be an integer from 64 to 256 kbps","保存协议与码率":"Save codec and bitrate","在音箱上确认配对":"Confirm pairing on the speaker","蓝牙配对请求":"Bluetooth pairing request","请核对音箱显示的数字后确认。":"Check the number on the speaker before confirming.","请输入音箱要求的 16 位数字 PIN。":"Enter the 16-digit PIN required by the speaker.","请输入音箱 PIN（1–16 位数字）。":"Enter the speaker PIN (1-16 digits).","请输入 6 位数字 passkey，保留前导零。":"Enter the 6-digit passkey, keeping leading zeros.","请在音箱上输入或确认上方数字，无需在本页回复。":"Enter or confirm this number on the speaker; no reply is needed here.","剩余 ":"Remaining "," 秒":" s","配对请求已过期，正在刷新状态":"Pairing expired; refreshing status","PIN / passkey 格式不正确，请保留前导零":"Invalid PIN / passkey; keep leading zeros","未启用":"Disabled","离线":"Offline","在线 / 就绪":"Online / ready","在线 / 初始化中":"Online / initializing","尚未连接":"No speaker connected","未知":"Unknown","音箱绝对音量":"Speaker absolute volume","S3 数字音量":"S3 digital volume","切换中 / 静音保护":"Switching / mute protection","秒":"s","曲目进度：AirPlay ":"Track progress: AirPlay ","；发送板 ":"; sender ","（缓存 ":" (cache ","固件未支持":"Unsupported by sender","此固件未启用 UART 蓝牙输出。":"UART Bluetooth output is disabled in this firmware.","发送板离线：请检查电源、共地和 UART 接线。":"Sender offline: check power, ground and UART wiring.","已手动断开，显式连接或重启后恢复自动连接。":"Manually disconnected; connect explicitly or restart to enable automatic connection.","请扫描并选择音箱。":"Scan and select a speaker.","媒体跟随 AirPlay 播放状态。":"Media follows AirPlay playback."," 最近错误：":" Last error: ","正在刷新 · ":"Refreshing / ","缓存 ":"Cache ","暂无已绑定设备":"No bonded devices","暂无发现设备":"No discovered devices","未命名设备":"Unnamed device"," · RSSI 未知":" / RSSI unknown"," · 已绑定":" / bonded","删除绑定：":"Remove bond: ","？当前设备需先断开。":"? Disconnect the current speaker first.","音频 MTU（字节）":"Audio MTU (bytes)","协商协议":"Negotiated codec","协议偏好":"Codec preference","编码码率（bps）":"Encoder bitrate (bps)","AAC 目标（bps）":"AAC target (bps)","音箱 AAC 上限（bps）":"Speaker AAC limit (bps)","AAC 协商值（bps）":"Negotiated AAC (bps)","协商采样率（Hz）":"Negotiated sample rate (Hz)","连接 RSSI 偏差":"Connection RSSI deviation","RSSI 年龄（ms）":"RSSI age (ms)","输入溢出次数":"Input overflows","输入超时次数":"Input timeouts","应用丢包":"Application packet drops","超 MTU 包":"Oversize MTU packets","有效负载上限（字节）":"Payload limit (bytes)","最大编码包（字节）":"Maximum encoded packet (bytes)","已提交包数":"Submitted packets","队列满次数":"Queue full count","蓝牙栈丢弃":"Bluetooth stack drops","当前拥塞":"Currently congested","拥塞次数":"Congestion events","可用内存（字节）":"Free memory (bytes)","最低可用内存（字节）":"Minimum free memory (bytes)","最大连续内存（字节）":"Largest free block (bytes)","PSRAM（字节）":"PSRAM (bytes)","I2S 最近块峰值（0–32768）":"Latest I2S block peak (0-32768)","编码前最近块峰值（0–32768）":"Latest encoder block peak (0-32768)","I2S 非零块数":"Nonzero I2S blocks","编码前非零块数":"Nonzero encoder blocks","距最近非零输入（ms）":"Last nonzero input age (ms)","距最近非零编码输入（ms）":"Last nonzero encoder input age (ms)","距最近完整输入块（ms）":"Last complete input block age (ms)","本次首包 RTP 时间戳":"First RTP timestamp this stream","最近包 RTP 时间戳":"Latest RTP timestamp","协议未知":"Unknown protocol"," · I2S 格式":" / I2S format: ","匹配":"match","不匹配":"mismatch"," · 输入重试 ":" / input retries "," · 正在配置发送板":" / configuring sender","状态":"Status","等待发送板返回此组参数":"Waiting for sender diagnostics","完成":"Done","失败":"Failed","：结果等待超时，请查看当前状态":": operation timed out; check current status","，请查看当前状态":"; check current status","：暂时无法查询结果，将继续等待":": result temporarily unavailable; waiting","无法读取蓝牙状态：":"Cannot read Bluetooth status: "};
function btL(text){return typeof cur!=='undefined'&&cur==='en'?(btEnglish[text]||text):text;}
async function loadAudioSync(){
  try{var r=await fetch('/api/audio/sync');var d=await r.json();
    if(!r.ok||!d.success)throw new Error(d.error||'Could not load sync offset');
    var input=document.getElementById('audio-sync-offset');
    input.min=d.min_ms;input.max=d.max_ms;input.value=d.offset_ms;}
  catch(e){msg('audio-sync-msg','Could not load sync offset','err');console.warn(e);}}
async function saveAudioSync(){
  var input=document.getElementById('audio-sync-offset');var value=Number(input.value);
  if(!input.value.trim()||!Number.isInteger(value)||!input.checkValidity()){
    msg('audio-sync-msg','Enter a whole number from -1000 to 1000 ms','err');return;}
  var save=document.getElementById('audio-sync-save');var reset=document.getElementById('audio-sync-reset');
  save.disabled=true;reset.disabled=true;
  try{var r=await fetch('/api/audio/sync',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({offset_ms:value})});
    var d=await r.json();if(r.ok&&d.success){input.value=d.offset_ms;msg('audio-sync-msg','Saved and applied!','ok');}
    else{msg('audio-sync-msg',d.error||'Could not save sync offset','err');}}
  catch(e){msg('audio-sync-msg','Could not save sync offset','err');console.error(e);}
  finally{save.disabled=false;reset.disabled=false;}}
function resetAudioSync(){document.getElementById('audio-sync-offset').value=0;return saveAudioSync();}

/* The Bluetooth panel uses cached HTTP polling; sharing the log WebSocket
   would mix JSON state with plaintext ESP logs. All remote strings use DOM text. */
var btStatus=null,btPair=null,btPairBoot=null,btPairDeadline=0,btOperations=new Map();
var btPollTimer=null,btPolling=false,btPollAgain=false,btLastDevices=0,btSettingsDirty=false,btSettingsPending=0;
function btEl(id){return document.getElementById(id);}
function btText(id,value){btEl(id).textContent=value==null||value===''?'-':String(value);}
function btErrorText(value){return typeof value==='string'?value:JSON.stringify(value||btL("未知错误"));}
function btMessage(text,type){var node=document.createElement('div');node.className='msg '+type;node.textContent=text;btEl('bt-msg').replaceChildren(node);}
function btAge(value){return value==null||value<0?btL("尚未获取"):(Math.round(value/100)/10)+btL(" 秒前");}
function btState(value){var labels={disconnected:btL("未连接"),connecting:btL("连接中"),connected:btL("已连接"),disconnecting:btL("断开中"),idle:btL("已暂停"),starting:btL("启动中"),running:btL("播放中"),waiting_input:btL("等待 I2S"),stopping:btL("暂停中"),fault:btL("故障")};return labels[value]||value||'-';}
async function btFetch(path,body){
  var abort=new AbortController();var timer=setTimeout(function(){abort.abort();},4000);
  try{var options={cache:'no-store',signal:abort.signal};
    if(body!==undefined){options.method='POST';options.headers={'Content-Type':'application/json'};options.body=JSON.stringify(body);}
    var response=await fetch(path,options);var result=await response.json();
    if(!response.ok){var error=new Error(btErrorText(result.error||response.status));error.http_status=response.status;throw error;}return result;
  }finally{clearTimeout(timer);}}
async function btSubmit(path,body,label){
  try{var result=await btFetch(path,body);if(!Number.isInteger(result.operation_id))throw new Error(btL("操作编号缺失"));
    btOperations.set(result.operation_id,{label:label,started:Date.now()});
    btMessage(label+btL("：已加入队列（")+result.operation_id+'）','info');btRequestPoll();return result.operation_id;
  }catch(error){btMessage(label+'：'+error.message,'err');return null;}}
function btAction(action,args){var labels={'bt.scan.start':btL("扫描设备"),'bt.scan.stop':btL("停止扫描"),'bt.connect':btL("连接 / 配对"),'bt.disconnect':btL("断开连接"),'bt.bond.remove':btL("删除绑定"),'bt.pair.reply':btL("回复配对"),'stream.start':btL("开始媒体"),'stream.stop':btL("暂停媒体"),retry:btL("重试播放")};
  return btSubmit('/api/bt/action',{action:action,args:args||{}},labels[action]||action);}
function btMarkSettingsDirty(){btSettingsDirty=true;}
function btSettingsBusy(){return !!btSettingsPending||Array.from(btOperations.values()).some(function(op){return op.settings;});}
async function btSaveToggle(name,input){
  var requested=input.checked;input.disabled=true;btSettingsPending++;
  try{var body={};body[name]=requested;var id=await btSubmit('/api/bt/settings',body,btL("保存设置"));if(id==null)input.checked=!requested;else btOperations.get(id).settings=true;}
  finally{btSettingsPending--;input.disabled=!!(btStatus&&!btStatus.enabled)||btSettingsBusy();}}
async function btSaveCodec(){
  var input=btEl('bt-aac-bitrate'),value=Number(input.value);
  if(!input.value.trim()||!Number.isInteger(value)||!input.checkValidity()){
    btMessage(btL("AAC 目标码率必须是 64–256 kbps 的整数"),'err');return;}
  btEl('bt-save-codec').disabled=true;btSettingsPending++;
  try{var id=await btSubmit('/api/bt/settings',{codec:btEl('bt-codec').value,aac_bitrate:value*1000},btL("保存协议与码率"));
    if(id!=null){btSettingsDirty=false;btOperations.get(id).settings=true;}
  }finally{btSettingsPending--;btEl('bt-save-codec').disabled=!!(btStatus&&!btStatus.enabled)||btSettingsBusy();}}
function btRenderPair(pair,boot){
  pair=pair&&pair.pending!==false&&pair.pair_id!=null?pair:null;
  if(!pair){btPair=null;btEl('bt-pair').hidden=true;return;}
  var changed=!btPair||btPair.pair_id!==pair.pair_id||btPairBoot!==boot;
  btPair=pair;btPairBoot=boot;btPairDeadline=performance.now()+Math.max(0,Number(pair.remaining_ms)||0);
  btEl('bt-pair').hidden=false;btText('bt-pair-device',pair.address);
  btText('bt-pair-title',pair.kind==='display'?btL("在音箱上确认配对"):btL("蓝牙配对请求"));
  btEl('bt-pair-number').textContent=pair.number==null?'':String(pair.number);
  var needsInput=pair.kind==='pin'||pair.kind==='passkey';
  var help=pair.kind==='confirm'?btL("请核对音箱显示的数字后确认。"):
    pair.kind==='pin'?(pair.min_16_digit?btL("请输入音箱要求的 16 位数字 PIN。"):btL("请输入音箱 PIN（1–16 位数字）。")):
    pair.kind==='passkey'?btL("请输入 6 位数字 passkey，保留前导零。"):btL("请在音箱上输入或确认上方数字，无需在本页回复。");
  btText('bt-pair-help',help);btEl('bt-pair-input').hidden=!needsInput;
  btEl('bt-pair-input').maxLength=pair.kind==='passkey'?6:16;
  if(changed)btEl('bt-pair-input').value='';
  btEl('bt-pair-accept').hidden=pair.kind==='display';btEl('bt-pair-reject').hidden=pair.kind==='display';
  btUpdateCountdown();}
function btUpdateCountdown(){if(!btPair)return;var left=Math.max(0,Math.ceil((btPairDeadline-performance.now())/1000));
  btText('bt-pair-time',left?btL("剩余 ")+left+btL(" 秒"):btL("配对请求已过期，正在刷新状态"));
  btEl('bt-pair-accept').disabled=!left;btEl('bt-pair-reject').disabled=!left;}
async function btPairReply(accept){
  if(!btPair||performance.now()>=btPairDeadline)return;
  var args={pair_id:btPair.pair_id,accept:accept,boot:btPairBoot};
  if(accept&&(btPair.kind==='pin'||btPair.kind==='passkey')){
    var value=btEl('bt-pair-input').value;var valid=btPair.kind==='passkey'?/^\d{6}$/.test(value):
      (btPair.min_16_digit?/^\d{16}$/.test(value):/^\d{1,16}$/.test(value));
    if(!valid){btMessage(btL("PIN / passkey 格式不正确，请保留前导零"),'err');return;}
    args[btPair.kind]=value;}
  btEl('bt-pair-accept').disabled=true;btEl('bt-pair-reject').disabled=true;
  await btAction('bt.pair.reply',args);}
function btRenderStatus(status){
  btStatus=status;var summary=status.summary||{},link=status.link||{},volume=status.volume||{},settings=status.settings||{};
  var settingsBusy=btSettingsBusy();
  btText('bt-online',!status.enabled?btL("未启用"):!status.online?btL("离线"):status.ready?btL("在线 / 就绪"):btL("在线 / 初始化中"));
  btText('bt-state',btState(summary.bt_state)+' / '+btState(summary.stream_state));
  btText('bt-peer',summary.peer||link.peer||btL("尚未连接"));
  var bitrate=link.encoder_bps||link.aac_negotiated_bps;
  btText('bt-codec-status',(summary.codec||link.codec||'-').toUpperCase()+(bitrate?' / '+Math.round(bitrate/1000)+' kbps':''));
  btText('bt-link-status',(link.audio_mtu==null?'-':link.audio_mtu+' B')+' / '+(link.negotiated_sample_rate||'-')+' Hz');
  btText('bt-volume-target',(status.airplay_db==null?'-':Number(status.airplay_db).toFixed(1)+' dB')+' / '+(status.target_volume==null?'-':status.target_volume+'/127'));
  var actual=volume.value!=null?volume.value:volume.reported_volume!=null?volume.reported_volume:volume.actual;
  btText('bt-volume-actual',actual==null?btL("未知"):actual+'/127'+(volume.age_ms!=null?'（'+btAge(volume.age_ms)+'）':''));
  var modes={physical:btL("音箱绝对音量"),software:btL("S3 数字音量"),handover:btL("切换中 / 静音保护")};
  btText('bt-volume-mode',(modes[status.volume_mode]||status.volume_mode||'-')+(status.volume_reason?' / '+status.volume_reason:''));
  var progress=status.playback_progress||{},sent=progress.transmitter||{};
  function trackTime(value){return value==null?btL("未知"):(value/1000).toFixed(1)+btL("秒");}
  btText('bt-track-progress',btL("曲目进度：AirPlay ")+trackTime(progress.position_ms)+' / '+trackTime(progress.duration_ms)+
    btL("；发送板 ")+(progress.supported?trackTime(sent.position_ms)+' / '+trackTime(sent.duration_ms)+btL("（缓存 ")+btAge(progress.cache_age_ms)+'）':btL("固件未支持")));
  var notice=!status.enabled?btL("此固件未启用 UART 蓝牙输出。"):!status.online?
    btL("发送板离线：请检查电源、共地和 UART 接线。"):status.inhibit_reason||
    (status.manual_disconnect?btL("已手动断开，显式连接或重启后恢复自动连接。"):
    !settings.last_peer?btL("请扫描并选择音箱。"):btL("媒体跟随 AirPlay 播放状态。"));
  if(status.last_error||summary.last_error)notice+=btL(" 最近错误：")+btErrorText(status.last_error||summary.last_error);
  notice+=btL("（缓存 ")+btAge(status.cache_age_ms)+'）';btText('bt-notice',notice);
  document.querySelectorAll('[data-bt-online]').forEach(function(button){button.disabled=!status.enabled||!status.online||!status.ready;});
  if(!settingsBusy){btEl('bt-auto-connect').checked=!!settings.auto_connect;btEl('bt-volume-sync').checked=!!settings.volume_sync;}
  btEl('bt-auto-connect').disabled=!status.enabled||settingsBusy;btEl('bt-volume-sync').disabled=!status.enabled||settingsBusy;
  btEl('bt-save-codec').disabled=!status.enabled||settingsBusy;
  if(!btSettingsDirty&&!settingsBusy){if(settings.codec)btEl('bt-codec').value=settings.codec;if(settings.aac_bitrate)btEl('bt-aac-bitrate').value=settings.aac_bitrate/1000;}
  btRenderPair(status.online?status.pairing:null,status.boot);}
var btDeviceCache={};
function btRenderDevices(type,cache){
  btDeviceCache[type]=cache;
  var parent=btEl('bt-'+type);parent.replaceChildren();var items=Array.isArray(cache.items)?cache.items:[];
  btText('bt-'+type+'-age',(cache.refreshing?btL("正在刷新 · "):'')+btL("缓存 ")+btAge(cache.age_ms));
  if(!items.length){var empty=document.createElement('p');empty.className='bt-note';empty.textContent=type==='bonded'?btL("暂无已绑定设备"):btL("暂无发现设备");parent.appendChild(empty);}
  items.forEach(function(device){
    var row=document.createElement('div');row.className='bt-device';var name=document.createElement('strong');name.textContent=device.name||btL("未命名设备");row.appendChild(name);
    var detail=document.createElement('p');detail.className='bt-note';detail.textContent=(device.address||'-')+(device.rssi_dbm==null?'':device.rssi_dbm===-127?btL(" · RSSI 未知"):' · '+device.rssi_dbm+' dBm')+(device.paired?btL(" · 已绑定"):'');row.appendChild(detail);
    var actions=document.createElement('div');actions.className='bt-actions';
    function button(label,action){var node=document.createElement('button');node.type='button';node.className='btn btn-secondary';node.textContent=label;
      node.setAttribute('data-bt-online','');node.disabled=!btStatus||!btStatus.online||!btStatus.ready;node.onclick=function(){
        if(action==='bt.bond.remove'&&!confirm(btL("删除绑定：")+(device.name||device.address)+btL("？当前设备需先断开。")))return;
        btAction(action,{address:device.address});};actions.appendChild(node);}
    button(btL("连接 / 配对"),'bt.connect');if(type==='bonded')button(btL("删除绑定"),'bt.bond.remove');row.appendChild(actions);parent.appendChild(row);});}
var btDiagLabels={audio_mtu:"音频 MTU（字节）",codec:"协商协议",codec_preference:"协议偏好",encoder_bps:"编码码率（bps）",aac_target_bps:"AAC 目标（bps）",aac_peer_max_bps:"音箱 AAC 上限（bps）",aac_negotiated_bps:"AAC 协商值（bps）",negotiated_sample_rate:"协商采样率（Hz）",rssi_delta:"连接 RSSI 偏差",rssi_age_ms:"RSSI 年龄（ms）",input_overflows:"输入溢出次数",input_timeouts:"输入超时次数",dropped_packets:"应用丢包",oversize_packets:"超 MTU 包",payload_limit:"有效负载上限（字节）",max_encoded_bytes:"最大编码包（字节）",sent_packets:"已提交包数",queue_full:"队列满次数",stack_drops:"蓝牙栈丢弃",congested:"当前拥塞",congestion_events:"拥塞次数",heap_free:"可用内存（字节）",heap_min:"最低可用内存（字节）",heap_largest:"最大连续内存（字节）",psram_bytes:"PSRAM（字节）"};
Object.assign(btDiagLabels,{input_peak:"I2S 最近块峰值（0–32768）",pcm_peak:"编码前最近块峰值（0–32768）",nonzero_input_blocks:"I2S 非零块数",nonzero_pcm_blocks:"编码前非零块数",last_nonzero_input_age_ms:"距最近非零输入（ms）",last_nonzero_pcm_age_ms:"距最近非零编码输入（ms）",last_input_age_ms:"距最近完整输入块（ms）",first_rtp_timestamp:"本次首包 RTP 时间戳",last_rtp_timestamp:"最近包 RTP 时间戳"});
function btRenderDiagnostics(cache){var table=btEl('bt-diag-table');table.replaceChildren();
  var host=btStatus||{};btText('bt-diag-meta',(host.protocol||btL("协议未知"))+' · boot '+(host.boot||'-')+
    btL(" · I2S 格式")+(host.format_ok===true?btL("匹配"):host.format_ok===false?btL("不匹配"):btL("未知"))+
    btL(" · 输入重试 ")+(host.input_retries||0)+(host.configuring?btL(" · 正在配置发送板"):''));
  btText('bt-diag-age',(cache.refreshing?btL("正在刷新 · "):'')+btL("缓存 ")+btAge(cache.age_ms));var data=cache.data;
  function row(key,value){var tr=document.createElement('tr'),label=document.createElement('th'),cell=document.createElement('td');
    label.scope='row';label.textContent=btL(btDiagLabels[key]||key);cell.textContent=value==null?btL("未知"):typeof value==='object'?JSON.stringify(value):String(value);tr.append(label,cell);table.appendChild(tr);}
  if(data&&typeof data==='object')Object.keys(data).forEach(function(key){row(key,data[key]);});else row(btL("状态"),btL("等待发送板返回此组参数"));
  var hostUart=btEl('bt-diag-section').value==='uart'?host.host_uart:null;
  if(hostUart)Object.keys(hostUart).forEach(function(key){row('S3.'+key,hostUart[key]);});
  btEl('bt-diag-raw').textContent=JSON.stringify(hostUart?{sender:cache,host_uart:hostUart}:cache,null,2);}
async function btPollOperations(){
  for(var item of Array.from(btOperations.entries())){
    var id=item[0],pending=item[1];
    try{var operation=await btFetch('/api/bt/operation?id='+id);
      pending.warned=false;
      if(operation.state==='done'||operation.state==='failed'){
        btOperations.delete(id);btMessage(pending.label+'：'+(operation.state==='done'?btL("完成"):btErrorText(operation.error||operation.result||btL("失败"))),operation.state==='done'?'ok':'err');
        btLastDevices=0;
      }else if(Date.now()-pending.started>120000){btOperations.delete(id);btMessage(pending.label+btL("：结果等待超时，请查看当前状态"),'err');}
    }catch(error){
      if(error.http_status===404||Date.now()-pending.started>120000){btOperations.delete(id);btMessage(pending.label+'：'+error.message+btL("，请查看当前状态"),'err');}
      else if(!pending.warned){pending.warned=true;btMessage(pending.label+btL("：暂时无法查询结果，将继续等待"),'info');}}}}
function btSchedulePoll(){clearTimeout(btPollTimer);btPollTimer=setTimeout(btPoll,document.hidden?5000:1000);}
function btRequestPoll(){clearTimeout(btPollTimer);if(btPolling){btPollAgain=true;return;}btPollTimer=setTimeout(btPoll,0);}
async function btPoll(){
  if(btPolling){btPollAgain=true;return;}btPolling=true;
  try{var status=await btFetch('/api/bt/status');btRenderStatus(status);
    if(status.enabled){
      if(!btLastDevices||Date.now()-btLastDevices>=((status.summary||{}).discovering?1000:5000)){
        btRenderDevices('discovered',await btFetch('/api/bt/devices?type=discovered'));
        btRenderDevices('bonded',await btFetch('/api/bt/devices?type=bonded'));btLastDevices=Date.now();}
      if(btEl('bt-diagnostics').open){var section=btEl('bt-diag-section').value;var cache=await btFetch('/api/bt/diagnostics?section='+encodeURIComponent(section));
        if(section===btEl('bt-diag-section').value)btRenderDiagnostics(cache);}
      await btPollOperations();}
  }catch(error){btText('bt-notice',btL("无法读取蓝牙状态：")+error.message);}
  finally{btPolling=false;if(btPollAgain){btPollAgain=false;btRequestPoll();}else btSchedulePoll();}}
window.initAnyPlayCube=function(){
  document.addEventListener('visibilitychange',btRequestPoll);
  setInterval(btUpdateCountdown,250);
  loadAudioSync();btRequestPoll();
};

window.onAnyPlayCubeLangChange=function(){
  if(btStatus)btRenderStatus(btStatus);
  Object.keys(btDeviceCache).forEach(function(type){btRenderDevices(type,btDeviceCache[type]);});
  btLastDevices=0;btRequestPoll();
};
