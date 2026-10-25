/* The graph uses the same normalized float coefficients as the S3 engine. */
(function (root) {
  'use strict';
  function coefficients(b, rate) {
    if (!b.enabled || (b.type !== 'high_pass' && b.type !== 'low_pass' && b.gain_db === 0)) return [1,0,0,0,0];
    var w=2*Math.PI*b.frequency_hz/rate,c=Math.cos(w),alpha=Math.sin(w)/(2*b.q),a=Math.pow(10,b.gain_db/40),beta=2*Math.sqrt(a)*alpha;
    var n,d;
    switch(b.type){
      case 'peak':n=[1+alpha*a,-2*c,1-alpha*a];d=[1+alpha/a,-2*c,1-alpha/a];break;
      case 'low_shelf':n=[a*((a+1)-(a-1)*c+beta),2*a*((a-1)-(a+1)*c),a*((a+1)-(a-1)*c-beta)];d=[(a+1)+(a-1)*c+beta,-2*((a-1)+(a+1)*c),(a+1)+(a-1)*c-beta];break;
      case 'high_shelf':n=[a*((a+1)+(a-1)*c+beta),-2*a*((a-1)+(a+1)*c),a*((a+1)+(a-1)*c-beta)];d=[(a+1)-(a-1)*c+beta,2*((a-1)-(a+1)*c),(a+1)-(a-1)*c-beta];break;
      case 'high_pass':n=[(1+c)/2,-(1+c),(1+c)/2];d=[1+alpha,-2*c,1-alpha];break;
      case 'low_pass':n=[(1-c)/2,1-c,(1-c)/2];d=[1+alpha,-2*c,1-alpha];break;
      default:throw new Error('filter');
    }
    return n.concat(d.slice(1)).map(function(v){return Math.fround(v/d[0]);});
  }
  function power(c,x){var s=Math.sqrt(Math.max(0,1-x*x)),c2=2*x*x-1,s2=2*s*x,nr=c[0]+c[1]*x+c[2]*c2,ni=c[1]*s+c[2]*s2,dr=1+c[3]*x+c[4]*c2,di=c[3]*s+c[4]*s2;return(nr*nr+ni*ni)/(dr*dr+di*di);}
  function peak(c){
    var n0=(c[0]+c[1]+c[2])**2,n1=-4*(c[1]*(c[0]+c[2])+4*c[0]*c[2]),n2=16*c[0]*c[2],d0=(1+c[3]+c[4])**2,d1=-4*(c[3]*(1+c[4])+4*c[4]),d2=16*c[4];
    var a=n2*d1-n1*d2,b=2*(n2*d0-n0*d2),d=n1*d0-n0*d1,points=[0,1],disc=b*b-4*a*d;
    if(Math.abs(a)<1e-24){if(Math.abs(b)>1e-24)points.push(-d/b);}else if(disc>=0){var q=-.5*(b+(b<0?-1:1)*Math.sqrt(disc));points.push(q/a,q?d/q:-b/(2*a));}
    return Math.sqrt(Math.max(1,...points.filter(x=>x>=0&&x<=1).map(x=>power(c,1-2*x))));
  }
  function design(config,rate){var c=config.bands.map(b=>coefficients(b,rate));return{coefficients:c,headroom_db:-c.reduce((s,v)=>s+20*Math.log10(peak(v)),0),sample_rate:rate};}
  function response(c,hz,rate){var x=Math.cos(2*Math.PI*hz/rate);return c.reduce((s,v)=>s+10*Math.log10(Math.max(1e-30,power(v,x))),0);}
  function valid(config){return config&&Array.isArray(config.bands)&&config.bands.length===15&&config.bands.every(b=>['peak','low_shelf','high_shelf','high_pass','low_pass'].includes(b.type)&&typeof b.enabled==='boolean'&&Number.isFinite(b.frequency_hz)&&b.frequency_hz>=20&&b.frequency_hz<=20000&&Number.isFinite(b.q)&&b.q>=.1&&b.q<=10&&Number.isFinite(b.gain_db)&&b.gain_db>=-12&&b.gain_db<=12&&Number.isInteger(b.gain_db*2)&&(!['high_pass','low_pass'].includes(b.type)||b.gain_db===0));}
  var api={coefficients,design,response,valid};
  if(typeof module!=='undefined'&&module.exports)module.exports=api;
  root.SoftwareEQMath=api;
})(typeof window!=='undefined'?window:globalThis);

(function(){
  'use strict';
  if(typeof document==='undefined'||typeof I18N==='undefined')return;
  Object.assign(I18N.zh,{
    seq_preset:'音效预设',seq_mode:'控制模式',seq_standard:'标准',seq_advanced:'高级',seq_response:'频响曲线',seq_curve_help:'根据均衡器参数计算，不代表音箱的实测频响。',seq_curve_eq:'均衡器',seq_curve_output:'预留余量后',seq_adjust:'音色调整',seq_empty:'在高级模式中启用一个滤波段，即可开始调整。',seq_live_hint:'调整会立即试听；保存后才能保留。离开页面后未保存的试听会自动结束。',seq_filters:'滤波设置',seq_discard:'放弃更改',seq_custom:'自定义',seq_original:'原声',seq_bass:'低音增强',seq_treble:'高音增强',seq_vocal:'人声清晰',seq_soft:'柔和',seq_peak:'峰值',seq_low_shelf:'低架',seq_high_shelf:'高架',seq_high_pass:'高通',seq_low_pass:'低通',seq_band:'滤波段',seq_frequency:'频率 (Hz)',seq_q:'Q 值',seq_gain:'增益 (dB)',seq_type:'类型',seq_headroom:'自动预留余量',seq_loading:'正在读取均衡器…',seq_failed:'无法读取均衡器，请重试。',seq_mismatch:'网页与固件不匹配，请更新配套网页文件。',seq_other:'另一页面正在试听。结束试听后可继续编辑。',seq_unsaved:'正在试听，尚未保存',seq_saved:'已保存',seq_invalid:'请检查频率、Q 值和增益的范围。',seq_preview_failed:'试听已停止，未保存的调整仍保留在此页。请重新调整或保存。',seq_save_failed:'保存未完成，请重试。设备已恢复到实际保存的设置。',seq_leave:'有尚未保存的音效，确定放弃并离开？',seq_saving:'正在保存…'
  });
  Object.assign(I18N.zh,{seq_response:'EQ 频响',seq_leave:'尚未保存更改',seq_leave_help:'保存后离开，或放弃本次调整。',seq_leave_save:'保存并离开',seq_leave_discard:'放弃并离开',seq_leave_cancel:'继续调整'});
  Object.assign(I18N.en,{
    seq_preset:'Sound profile',seq_mode:'Controls',seq_standard:'Standard',seq_advanced:'Advanced',seq_response:'EQ response',seq_curve_help:'Calculated equalizer response, not a measurement of the speaker.',seq_curve_eq:'EQ',seq_curve_output:'With headroom',seq_adjust:'Adjust sound',seq_empty:'Enable a band in Advanced to start adjusting.',seq_live_hint:'Changes play immediately. Save to keep them. Unsaved previews end automatically when you leave.',seq_filters:'Filter settings',seq_discard:'Discard changes',seq_custom:'Custom',seq_original:'Original',seq_bass:'Bass boost',seq_treble:'Treble boost',seq_vocal:'Clear vocals',seq_soft:'Warm',seq_peak:'Peak',seq_low_shelf:'Low shelf',seq_high_shelf:'High shelf',seq_high_pass:'High-pass',seq_low_pass:'Low-pass',seq_band:'Band',seq_frequency:'Frequency (Hz)',seq_q:'Q',seq_gain:'Gain (dB)',seq_type:'Type',seq_headroom:'Automatic headroom',seq_loading:'Loading equalizer…',seq_failed:'Could not load the equalizer. Please retry.',seq_mismatch:'The webpage and firmware do not match. Update the matching webpage files.',seq_other:'Another page is previewing audio. Editing is available when that preview ends.',seq_unsaved:'Previewing · Not saved',seq_saved:'Saved',seq_invalid:'Check the frequency, Q and gain ranges.',seq_preview_failed:'Preview stopped. Your unsaved changes remain on this page. Adjust again or save to retry.',seq_save_failed:'Could not finish saving. The device is using its stored settings. Please retry.',seq_leave:'Unsaved changes',seq_leave_help:'Save your sound settings before leaving, or discard these changes.',seq_leave_save:'Save and leave',seq_leave_discard:'Discard and leave',seq_leave_cancel:'Keep editing',seq_saving:'Saving…'
  });
  const presetIds=['custom','original','bass','treble','vocal','soft'],types=['peak','low_shelf','high_shelf','high_pass','low_pass'];
  const clone=value=>JSON.parse(JSON.stringify(value)),el=id=>document.getElementById(id),pass=b=>b.type==='high_pass'||b.type==='low_pass';
  let state=null,draft=null,presets={},token=null,sequence=0,dirty=false,saving=false,compatible=false,busy=false,timer=null,editVersion=0,lastPreview=-1,noticeKey='seq_loading';
  const clientId=(typeof crypto!=='undefined'&&crypto.getRandomValues)?Array.from(crypto.getRandomValues(new Uint32Array(4))).map(n=>n.toString(16).padStart(8,'0')).join(''):Date.now().toString(16)+Math.random().toString(16).slice(2).padEnd(20,'0');
  function notice(key){noticeKey=key;el('eq-notice').textContent=key?t(key):'';}
  function controls(){
    const other=state&&state.preview.active&&!token&&state.preview.client_id!==clientId;
    el('eq-controls').disabled=!compatible||!state||saving||!!state.storage_error||other;
    el('eq-save').disabled=!compatible||!state||!!state.storage_error||other||!dirty||saving||!draft||!SoftwareEQMath.valid(draft);
    el('eq-cancel').disabled=(!dirty&&!token)||saving;
    el('eq-save-state').textContent=saving?t('seq_saving'):dirty?t('seq_unsaved'):'';
    if(window.refreshThemedSelects)window.refreshThemedSelects();
  }
  async function request(body){
    const abort=new AbortController(),timeout=setTimeout(()=>abort.abort(),8000);
    try{const response=await fetch('/api/audio/eq',body?{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body),signal:abort.signal}:{cache:'no-store',signal:abort.signal});
      const value=await response.json();if(!response.ok||!value.success){const e=new Error(value.error||'request');e.status=response.status;throw e;}return value;
    }finally{clearTimeout(timeout);}
  }
  function adopt(next,replace){
    state=next;if(next.presets)next.presets.forEach(p=>presets[p.preset]=p);
    if(replace){draft=clone(next.config);dirty=false;lastPreview=-1;render();}
    controls();
  }
  async function acquire(){if(token)return;const next=await request({action:'acquire',client_id:clientId,base_revision:state.revision});token=next.token;sequence=next.preview.sequence||0;adopt(next,false);}
  async function load(replace=true){
    try{const next=await request();adopt(next,replace);notice(next.storage_error?'seq_failed':next.preview.active&&!token&&next.preview.client_id!==clientId?'seq_other':'');el('eq-retry').hidden=!next.storage_error;}
    catch(e){notice('seq_failed');el('eq-retry').hidden=false;}
  }
  function frequency(value){return value>=1000?(value/1000).toLocaleString(getLang(),{maximumFractionDigits:2})+'k':String(Math.round(value));}
  function option(value,key){const o=document.createElement('option');o.value=value;o.textContent=t(key);return o;}
  function label(text,input){const l=document.createElement('label'),span=document.createElement('span');span.textContent=text;l.append(span,input);return l;}
  function render(){
    if(!draft)return;
    const preset=el('eq-preset');preset.replaceChildren(...presetIds.map(id=>option(id,'seq_'+id)));preset.value=draft.preset;el('eq-mode').value=draft.mode;
    renderSliders();renderList();draw();controls();
  }
  function renderSliders(){
    const list=el('eq-sliders');list.replaceChildren();let count=0;
    draft.bands.forEach((band,index)=>{if(!band.enabled)return;++count;
      const wrap=document.createElement('div');wrap.className='software-eq-band';
      const output=document.createElement('output'),slider=document.createElement('input'),caption=document.createElement('label');
      slider.type='range';slider.id='eq-slider-'+index;slider.dataset.band=index;
      slider.min=pass(band)?0:-12;slider.max=pass(band)?1000:12;slider.step=pass(band)?1:.5;slider.value=pass(band)?Math.log(band.frequency_hz/20)/Math.log(1000)*1000:band.gain_db;
      slider.setAttribute('aria-label',t('seq_band')+' '+(index+1)+' '+t('seq_'+band.type));
      function values(){output.textContent=pass(band)?frequency(band.frequency_hz)+' Hz':(band.gain_db>0?'+':'')+band.gain_db+' dB';caption.textContent=(index+1)+' · '+(pass(band)?t('seq_'+band.type):frequency(band.frequency_hz)+' Hz');}
      slider.addEventListener('input',()=>{if(pass(band))band.frequency_hz=Math.round(20*Math.pow(1000,Number(slider.value)/1000));else band.gain_db=Number(slider.value);const input=el('eq-'+(pass(band)?'frequency_hz':'gain_db')+'-'+index);if(input)input.value=pass(band)?band.frequency_hz:band.gain_db;values();changed(true);});
      caption.className='eq-band-label';caption.htmlFor=slider.id;values();wrap.append(output,slider,caption);list.append(wrap);
    });el('eq-empty').hidden=count!==0;
  }
  function renderList(){
    el('eq-advanced').hidden=draft.mode!=='advanced';const list=el('eq-filter-list');
    if(list.children.length){
      draft.bands.forEach((band,index)=>{
        const row=list.children[index];row.querySelector('.eq-filter-enabled>span').textContent=t('seq_band')+' '+(index+1);
        el('eq-enabled-'+index).checked=band.enabled;const select=el('eq-type-'+index);select.value=band.type;
        select.closest('label').querySelector(':scope>span').textContent=t('seq_type');Array.from(select.options).forEach(o=>o.textContent=t('seq_'+o.value));
        ['frequency_hz','q','gain_db'].forEach(key=>{const input=el('eq-'+key+'-'+index);input.value=band[key];input.disabled=key==='gain_db'&&pass(band);input.closest('label').querySelector('span').textContent=t(key==='frequency_hz'?'seq_frequency':key==='gain_db'?'seq_gain':'seq_q');});
      });if(window.refreshThemedSelects)window.refreshThemedSelects();return;
    }
    draft.bands.forEach((band,index)=>{
      const row=document.createElement('div');row.className='eq-filter';row.dataset.band=index;
      const checkbox=document.createElement('input');checkbox.type='checkbox';checkbox.checked=band.enabled;checkbox.id='eq-enabled-'+index;
      const enabled=label(t('seq_band')+' '+(index+1),checkbox);enabled.className='eq-filter-enabled';checkbox.addEventListener('change',()=>{draft.bands[index].enabled=checkbox.checked;changed(true);renderSliders();});
      const select=document.createElement('select');select.id='eq-type-'+index;select.append(...types.map(type=>option(type,'seq_'+type)));select.value=band.type;
      select.addEventListener('change',()=>{const current=draft.bands[index];current.type=select.value;if(pass(current)){current.gain_db=0;current.q=.707;}changed(true);renderList();renderSliders();});
      const typeLabel=label(t('seq_type'),select);typeLabel.className='eq-filter-type';row.append(enabled,typeLabel);
      [['frequency_hz',20,20000,1,'seq_frequency'],['q',.1,10,'any','seq_q'],['gain_db',-12,12,.5,'seq_gain']].forEach(([key,min,max,step,title])=>{
        const input=document.createElement('input');input.type='number';input.id='eq-'+key+'-'+index;input.min=min;input.max=max;input.step=step;input.value=band[key];input.disabled=key==='gain_db'&&pass(band);input.inputMode='decimal';
        input.addEventListener('input',()=>{draft.bands[index][key]=input.value===''?NaN:Number(input.value);changed(true);renderSliders();});row.append(label(t(title),input));
      });list.append(row);
    });if(window.refreshThemedSelects)window.refreshThemedSelects();
  }
  function draw(actual){
    if(!draft||!SoftwareEQMath.valid(draft))return;
    const design=actual||SoftwareEQMath.design(draft,state?state.sample_rate:44100),svgNS='http://www.w3.org/2000/svg',grid=el('eq-grid');grid.replaceChildren();
    const low=Math.min(-24,Math.floor((design.headroom_db-24)/12)*12),high=24,x=hz=>48+Math.log(hz/20)/Math.log(1000)*650,y=db=>18+(high-Math.max(low,Math.min(high,db)))/(high-low)*205;
    function svg(tag,attrs,text){const node=document.createElementNS(svgNS,tag);Object.entries(attrs).forEach(([key,value])=>node.setAttribute(key,value));if(text!==undefined)node.textContent=text;grid.append(node);}
    [20,100,1000,10000,20000].forEach(hz=>{svg('line',{x1:x(hz),x2:x(hz),y1:18,y2:223});svg('text',{x:x(hz),y:245,'text-anchor':'middle'},frequency(hz));});
    for(let i=0;i<=4;i++){const db=high-(high-low)*i/4;svg('line',{x1:48,x2:698,y1:y(db),y2:y(db)});svg('text',{x:40,y:y(db)+4,'text-anchor':'end'},String(Math.round(db)));}
    let curve='',headroom='';for(let i=0;i<=320;i++){const hz=20*Math.pow(1000,i/320),db=SoftwareEQMath.response(design.coefficients,hz,design.sample_rate);curve+=(i?'L':'M')+x(hz).toFixed(2)+','+y(db).toFixed(2);headroom+=(i?'L':'M')+x(hz).toFixed(2)+','+y(db+design.headroom_db).toFixed(2);}
    el('eq-response-line').setAttribute('d',curve);el('eq-output-line').setAttribute('d',headroom);el('eq-headroom').textContent=t('seq_headroom')+' '+design.headroom_db.toFixed(1)+' dB';
  }
  function changed(custom){
    if(custom){draft.preset='custom';el('eq-preset').value='custom';}
    dirty=true;++editVersion;controls();
    if(!SoftwareEQMath.valid(draft)){notice('seq_invalid');clearTimeout(timer);return;}
    notice('');draw();clearTimeout(timer);timer=setTimeout(preview,120);
  }
  async function preview(){
    if(busy||saving||!dirty||!SoftwareEQMath.valid(draft)||!compatible)return;
    busy=true;const version=editVersion,config=clone(draft);
    try{await acquire();const next=await request({action:'preview',token,sequence:++sequence,config});adopt(next,false);lastPreview=version;if(version===editVersion)draw(next);notice('');}
    catch(e){token=null;notice(e.status===409?'seq_other':'seq_preview_failed');try{adopt(await request(),false);}catch(ignore){/* Keep the local draft. */}}
    finally{busy=false;controls();if(lastPreview===version&&version!==editVersion)timer=setTimeout(preview,120);}
  }
  async function settle(){while(busy)await new Promise(resolve=>setTimeout(resolve,20));}
  async function save(){
    if(!dirty||saving||!SoftwareEQMath.valid(draft))return false;let success=false;clearTimeout(timer);saving=true;controls();await settle();
    try{await acquire();const next=await request({action:'save',token,sequence:++sequence,config:clone(draft)});token=null;adopt(next,true);notice('seq_saved');success=true;}
    catch(e){token=null;try{adopt(await request(),false);}catch(ignore){/* Device unavailable. */}notice(e.status===409?'seq_other':'seq_save_failed');}
    finally{saving=false;controls();}
    return success;
  }
  async function discard(){
    clearTimeout(timer);saving=true;controls();await settle();
    try{if(token)await request({action:'cancel',token});token=null;await load(true);}
    catch(e){token=null;notice('seq_preview_failed');}
    finally{saving=false;controls();}
  }
  async function heartbeat(){
    if(document.hidden||!token||busy||saving)return;
    busy=true;let acknowledged=false;try{adopt(await request({action:'heartbeat',token}),false);acknowledged=true;}catch(e){token=null;notice('seq_preview_failed');try{adopt(await request(),false);}catch(ignore){}}
    finally{busy=false;controls();if(acknowledged&&dirty&&editVersion!==lastPreview){clearTimeout(timer);timer=setTimeout(preview,0);}}
  }
  async function init(){
    notice('seq_loading');
    try{const response=await fetch('/product-manifest.json',{cache:'no-store'}),manifest=await response.json();
      compatible=response.ok&&window.PRODUCT_ID==='anyplay-cube'&&window.WEBUI_SCHEMA===3&&manifest.product_id==='anyplay-cube'&&manifest.webui_schema===3&&!!(window.PRODUCT_CAPABILITIES||{}).software_eq;
      if(!compatible){notice('seq_mismatch');controls();return;}await load(true);
    }catch(e){notice('seq_failed');el('eq-retry').hidden=false;}
  }
  document.addEventListener('DOMContentLoaded',()=>{
    el('eq-preset').addEventListener('change',()=>{const mode=draft.mode,id=el('eq-preset').value;draft=id==='custom'?{preset:id,mode,bands:clone(state.custom_bands)}:clone(presets[id]);draft.mode=mode;render();changed(false);});
    el('eq-mode').addEventListener('change',()=>{draft.mode=el('eq-mode').value;renderList();changed(false);});
    el('eq-save').addEventListener('click',save);el('eq-cancel').addEventListener('click',discard);el('eq-retry').addEventListener('click',init);
    el('eq-back').addEventListener('click',async event=>{
      if(!dirty)return;event.preventDefault();
      const dialog=el('eq-leave-dialog');dialog.returnValue='cancel';
      const choice=await new Promise(resolve=>{dialog.addEventListener('close',()=>resolve(dialog.returnValue),{once:true});dialog.showModal();el('eq-leave-cancel').focus();});
      if(choice==='save'){if(await save())location.href='/#audio';}
      else if(choice==='discard'){await discard();if(!dirty)location.href='/#audio';}
    });
    const previous=window.onLangChange;window.onLangChange=function(language){if(previous)previous(language);render();notice(noticeKey);};
    init();setInterval(heartbeat,10000);setInterval(()=>{if(!document.hidden&&!token&&!dirty&&!saving&&!busy)load(true);},5000);
  });
  window.addEventListener('beforeunload',event=>{if(dirty){event.preventDefault();event.returnValue='';}});
  window.addEventListener('pagehide',()=>{if(token&&navigator.sendBeacon)navigator.sendBeacon('/api/audio/eq',new Blob([JSON.stringify({action:'cancel',token})],{type:'application/json'}));});
})();
