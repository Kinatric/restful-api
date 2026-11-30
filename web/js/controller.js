(() => {
  'use strict';
  const $=id=>document.getElementById(id),bridge=RestPad;
  const portraitPhone=window.matchMedia('(pointer: coarse) and (orientation: portrait) and (max-width: 600px)');
  let snapshot={link:0,online:false,canControl:false,canStop:false,driveEnabled:false,fsm:''};
  let toastTimer,lastError='',leftPointer=null,rightPointer=null,settingsOpen=false;
  const pointerButtons=new Map();
  function notice(text){$('toast').textContent=text;$('toast').classList.add('visible');clearTimeout(toastTimer);toastTimer=setTimeout(()=>$('toast').classList.remove('visible'),2800);}
  function invoke(method,...args){try{return bridge&&bridge[method](...args);}catch(error){notice('Call failed: '+error.message);return undefined;}}
  const model=new GamepadModel(value=>invoke('action',value),notice);
  const enterRlButton=$('enterRlButton');
  enterRlButton.addEventListener('click',()=>{
    if(!settingsOpen&&!bridge.state.driveEnabled)model.enterRl(bridge.state);
    render();
  });
  function resetVisuals(){
    document.querySelectorAll('.active').forEach(el=>el.classList.remove('active'));
    for(const id of ['leftStick','rightStick']){
      const base=$(id);
      base.querySelector('.knob').style.transform='translate(0px,0px)';
      base.setAttribute('aria-valuetext','Centered');
    }
    leftPointer=rightPointer=null;
    pointerButtons.clear();
  }
  function cancel(){model.reset();resetVisuals();invoke('cancel');}
  window.cancelControllerInput=cancel;
  for(const element of document.querySelectorAll('[data-key]')){
    const key=element.dataset.key;
    element.addEventListener('pointerdown',event=>{
      event.preventDefault();if(settingsOpen)return;
      const pointers=pointerButtons.get(key)||new Set();
      pointers.add(event.pointerId);pointerButtons.set(key,pointers);element.setPointerCapture(event.pointerId);element.classList.add('active');
      if(pointers.size===1)model.button(key,true,snapshot);
    });
    element.addEventListener('pointerup',event=>{
      event.preventDefault();const pointers=pointerButtons.get(key);if(!pointers||!pointers.delete(event.pointerId))return;
      if(!pointers.size){element.classList.remove('active');model.button(key,false,snapshot);}
      if(element.hasPointerCapture(event.pointerId))element.releasePointerCapture(event.pointerId);
    });
    element.addEventListener('pointercancel',cancel);
    element.addEventListener('lostpointercapture',event=>{const pointers=pointerButtons.get(key);if(pointers&&pointers.has(event.pointerId))cancel();});
  }
  function stick(id,isLeft){
    const base=$(id),knob=base.querySelector('.knob');
    function move(event){
      const rect=base.getBoundingClientRect(),range=rect.width*.255;
      const dx=event.clientX-rect.left-rect.width/2;
      const dy=event.clientY-rect.top-rect.height/2;
      // Convert the phone's touch coordinates back to the rotated handpad axes.
      let x=portraitPhone.matches?dy:dx;
      let y=portraitPhone.matches?-dx:dy;
      const distance=Math.hypot(x,y);if(distance>range){x*=range/distance;y*=range/distance;}
      knob.style.transform=`translate(${x}px,${y}px)`;
      if(isLeft){model.axis('lx',x/range);model.axis('ly',-y/range);}else model.axis('rx',x/range);
      base.setAttribute('aria-valuetext',`${(x/range).toFixed(2)}, ${(-y/range).toFixed(2)}`);
    }
    base.addEventListener('pointerdown',event=>{
      event.preventDefault();if(settingsOpen||(isLeft?leftPointer:rightPointer)!==null)return;
      if(isLeft)leftPointer=event.pointerId;else rightPointer=event.pointerId;
      base.setPointerCapture(event.pointerId);move(event);
    });
    base.addEventListener('pointermove',event=>{if((isLeft?leftPointer:rightPointer)===event.pointerId){event.preventDefault();move(event);}});
    base.addEventListener('pointerup',event=>{
      if((isLeft?leftPointer:rightPointer)!==event.pointerId)return;
      if(isLeft){leftPointer=null;model.axis('lx',0);model.axis('ly',0);}else{rightPointer=null;model.axis('rx',0);}
      knob.style.transform='translate(0px,0px)';base.setAttribute('aria-valuetext','Centered');
      if(base.hasPointerCapture(event.pointerId))base.releasePointerCapture(event.pointerId);
    });
    base.addEventListener('pointercancel',cancel);
    base.addEventListener('lostpointercapture',event=>{if((isLeft?leftPointer:rightPointer)===event.pointerId)cancel();});
  }
  stick('leftStick',true);stick('rightStick',false);
  document.addEventListener('contextmenu',event=>event.preventDefault());
  window.addEventListener('blur',cancel);window.addEventListener('pagehide',cancel);
  portraitPhone.addEventListener('change',cancel);
  document.addEventListener('visibilitychange',()=>{if(document.hidden)cancel();});
  function render(){
    snapshot=bridge.state;
    const status=snapshot.status||'No device connected';
    $('linkText').textContent=snapshot.online&&snapshot.model?`${snapshot.model.toUpperCase()} · ${status}`:status;
    $('connection').className='connection'+(snapshot.online?(snapshot.canControl?' online':' waiting'):'');
    $('menuIndicator').className='menu-indicator'+(snapshot.online?(snapshot.canControl?' online':' waiting'):'');
    $('fsm').textContent=snapshot.fsm||'Not connected';$('phase').textContent=snapshot.fault||snapshot.phase||(!bridge?'Browser preview · Controls unavailable':'Connect to read robot state');
    $('authorization').textContent=snapshot.online?status:'Waiting for connection';
    $('feedback').textContent=snapshot.online?(snapshot.jointValid?'Joint feedback valid':'Feedback pending verification'):'—';
    const env={sim:'Simulation',mock:'Protocol test',hardware:'Hardware'};
    $('environment').textContent=snapshot.online?(env[snapshot.environment]||'Discovered'):'Offline';
    $('rtt').textContent=snapshot.rttMs===undefined?'— ms':snapshot.rttMs+' ms';
    $('sdkVersion').textContent=snapshot.sdkVersion?'v'+snapshot.sdkVersion:'—';
    $('guid').textContent=snapshot.guid||'Available after connection';
    $('liveStatus').textContent=status;
    $('lastCommand').textContent=snapshot.lastCommand||'—';
    const active=!!snapshot.link;

    $('connectButton').disabled=active;
    $('disconnectButton').disabled=snapshot.link!==2;
    $('appToken').disabled=active;
    $('copyGuid').disabled=!snapshot.guid;
    enterRlButton.disabled=!snapshot.online||!snapshot.canControl||snapshot.driveEnabled;
    if(snapshot.driveEnabled)enterRlButton.textContent=snapshot.fsm==='RL'?'RL enabled':'Entering RL…';
    else enterRlButton.textContent=snapshot.fsm==='RL'?'Resume stick control':'Enter RL';
    if(snapshot.error&&snapshot.error!==lastError)notice(snapshot.error);
    lastError=snapshot.error||'';
    const hint=snapshot.fault||(!snapshot.online?'Connect to a device from the menu':!snapshot.canControl?status:snapshot.driveEnabled?(snapshot.fsm!=='RL'?'Entering RL. Keep both sticks centered':!model.neutralReady?'Release buttons and center sticks for 100 ms':'Move with the sticks · Release to decelerate and stop'):snapshot.fsm==='RL'?'Center the sticks, then click "Resume stick control"':'Press A to stand up, then click "Enter RL"');
    $('hint').textContent=hint;$('hint').className='hint'+(snapshot.fault?' warning':'');
  }
  function openSettings(){
    cancel();settingsOpen=true;
    $('endpoint').value=location.origin;
    $('settingsError').textContent='';
    render();$('settings').showModal();
  }
  $('settingsButton').onclick=openSettings;
  $('closeSettings').onclick=()=>$('settings').close();
  $('settings').addEventListener('close',()=>{settingsOpen=false;$('appToken').value=$('appToken').defaultValue;cancel();});
  $('settings').addEventListener('cancel',()=>{settingsOpen=false;cancel();});
  $('settingsForm').onsubmit=async event=>{
    event.preventDefault();
    if(bridge.state.link)return;
    $('settingsError').textContent='';
    try{
      const connecting=bridge.connect($('appToken').value);
      render();
      await connecting;
      $('settings').close();
    }
    catch(e){$('settingsError').textContent=e.message;}
    finally{render();}
  };
  $('disconnectButton').onclick=()=>bridge.disconnect().catch(e=>notice(e.message));
  $('copyGuid').onclick=async()=>{
    if(navigator.clipboard){
      try{await navigator.clipboard.writeText(snapshot.guid);notice('Device ID copied');return;}
      catch{}
    }
    const selection=window.getSelection(), range=document.createRange();
    range.selectNodeContents($('guid'));
    selection.removeAllRanges();
    selection.addRange(range);
    if(document.execCommand('copy')){
      selection.removeAllRanges();
      notice('Device ID copied');
    }else notice('Device ID selected. Copy it manually.');
  };
  const keys={KeyA:'A',KeyB:'B',KeyL:'LB',KeyR:'RB',KeyX:'X',ArrowUp:'UP'};
  function keyEvent(event){
    const btn=keys[event.code];
    if(!btn||event.repeat||settingsOpen||event.ctrlKey||event.metaKey||event.altKey)return;
    event.preventDefault();
    const down=event.type==='keydown';
    document.querySelector('[data-key="'+btn+'"]').classList.toggle('active',down);
    model.button(btn,down,bridge.state);
  }
  window.addEventListener('keydown',keyEvent);window.addEventListener('keyup',keyEvent);
  setInterval(()=>{
    if(document.hidden||settingsOpen)return;
    const velocity=model.frame(performance.now(),snapshot);
    if(bridge)invoke('input',...velocity);
    $('target').textContent=`vx ${velocity[0].toFixed(2)} · vy ${velocity[1].toFixed(2)} · yaw ${velocity[2].toFixed(2)}`;
  },50);
  setInterval(render,150);render();
})();
