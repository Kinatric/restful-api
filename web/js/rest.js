'use strict';
const RestPad = (() => {
  const initial = () => ({link:0,online:false,status:'No device connected',fsm:'',driveEnabled:false});
  const state = initial();
  const pageRequests = new Map();
  let session='', seq=0, generation=0, arm=0, lastGood=0, lastFrame=0, held=false, moving=false, busy=false, polling=false;
  let limits, unlock, credential='';
  const offline = () => Object.assign(state,initial(),{canControl:false,canStop:false,error:'',guid:'',model:''});
  function showError(error){state.error=error.message;}
  function newRequestId(){
    if(crypto.randomUUID)return crypto.randomUUID();
    const bytes=crypto.getRandomValues(new Uint8Array(16));
    bytes[6]=(bytes[6]&0x0f)|0x40;
    bytes[8]=(bytes[8]&0x3f)|0x80;
    const hex=Array.from(bytes,byte=>byte.toString(16).padStart(2,'0')).join('');
    return [hex.slice(0,8),hex.slice(8,12),hex.slice(12,16),hex.slice(16,20),hex.slice(20)].join('-');
  }
  async function request(path, method='GET', body, id=session){
    const start=performance.now();
    const headers={Authorization:'Bearer '+credential};
    if(id)headers['X-Control-Session']=id;
    if(body)headers['Content-Type']='application/json';
    const response=await fetch('/api/v1/'+path,{method,headers,body:body?JSON.stringify(body):undefined,
      cache:'no-store',credentials:'omit',redirect:'error',signal:AbortSignal.timeout(2400)});
    const value=response.status===204?{}:await response.json();
    if(!response.ok)throw new Error(value.error?.code||('HTTP '+response.status));
    state.rttMs=Math.round(performance.now()-start);
    return value.data;
  }
  async function poll(){
    if(!session||polling)return;
    polling=true;
    const gen=generation;
    try{
      const s=await request('state?include=joints');
      if(gen!==generation)return;
      const c=s.control;
      if(state.driveEnabled && (!c.can_request_motion || (held&&!c.owned_by_this_session))) cancel(false);
      held=state.driveEnabled && (held||c.owned_by_this_session);
      lastGood=performance.now();
      Object.assign(state,{online:true,link:2,fsm:s.motion.fsm_state||'',phase:s.motion.action_phase||'',
        canControl:c.can_request_motion,canStop:c.can_request_stop,jointValid:s.joints?.valid,environment:s.environment,
        status:!c.session_ready?'Waiting for an onboard motion session':c.owned_by_this_session?'This session has control':
          c.can_request_motion?'Control available':c.owner_type==='local'?'Local controller has priority':'Another source has control'});
    }catch(e){
      if(gen===generation){
        cancel(false);Object.assign(state,{online:false,canControl:false,canStop:false,status:e.message});
        if(e.message==='SESSION_INVALID'){drop();state.error='Session expired. Please reconnect.';}
      }
    }finally{polling=false;}
  }
  function drop(){generation++;arm++;session='';credential='';held=moving=false;offline();if(unlock){unlock();unlock=null;}}
  async function connect(token){
    if(state.link)return;
    const gen=++generation;
    state.link=1;state.status='Connecting';
    try{
      credential=token.trim();
      if(!credential)throw new Error('Enter a control token');
      if(navigator.locks){
        const acquired=await new Promise((resolve,reject)=>navigator.locks.request('kinatric-web-controller',
          {ifAvailable:true},lock=>{resolve(Boolean(lock));return lock?new Promise(done=>unlock=done):undefined;}).catch(reject));
        if(!acquired)throw new Error('Another tab is already connected');
      }
      const device=await request('device');
      const paired=localStorage.getItem('kinatric-device');
      if(paired && paired!==device.device_id)throw new Error('The device ID at this address does not match the initial pairing');
      const key='kinatric-request-'+device.device_id;
      let rid;
      if(unlock){
        rid=localStorage.getItem(key)||newRequestId();
        localStorage.setItem(key,rid);
      }else{
        // When Web Locks are unavailable, a tab must not recover another tab's session.
        rid=pageRequests.get(key)||newRequestId();
        pageRequests.set(key,rid);
      }
      const opened=await request('control/session','POST',{device_id:device.device_id,request_id:rid});
      if(gen!==generation){await request('control/session','DELETE',undefined,opened.session_id);return;}
      session=opened.session_id;seq=opened.next_seq-1;limits=device.move_limits;
      localStorage.setItem('kinatric-device',device.device_id);
      Object.assign(state,{link:2,guid:device.device_id,model:device.model,sdkVersion:device.api_version});
      await poll();
    }catch(e){if(gen===generation)drop();throw e;}
  }
  async function command(path,args={}){
    const serial=++seq, gen=generation;
    try{
      const result=await request(path,'POST',{request_id:newRequestId(),seq:serial,...args});
      if(gen===generation)state.lastCommand=path+' · 202 · #'+serial;
      return result;
    }catch(error){
      if(gen===generation)state.lastCommand=path+' · '+error.message;
      throw error;
    }
  }
  function cancel(send=true){
    ++arm;
    const active=state.driveEnabled||moving;
    state.driveEnabled=false;moving=held=false;
    if(active&&send&&session)command('sport/stop').catch(showError);
  }
  async function disconnect(){
    if(!session){drop();return;}
    const id=session;
    const active=state.driveEnabled||moving;
    cancel(false);
    try{if(active)await command('sport/stop');}
    finally{try{await request('control/session','DELETE',undefined,id);}finally{drop();}}
  }
  async function action(value){
    if(!session || !state.online || performance.now()-lastGood>750)return;
    cancel(false);
    const epoch=arm;
    const path={0:'stand-up',1:'stand-down',2:'damp',4:'move'}[value];
    if(!path)return;
    try{
      if(value===4){state.driveEnabled=true;lastFrame=performance.now();}
      busy=true;
      await command('sport/'+path,value===4?{vx:0,vy:0,vyaw:0}:{});
      if(epoch===arm)state.error='';
    }catch(e){if(epoch===arm){cancel(false);showError(e);}}
    finally{busy=false;}
  }
  async function input(x,y,yaw){
    const now=performance.now(),gap=now-lastFrame;
    lastFrame=now;
    if(!state.driveEnabled || !session)return;
    if(gap>200){cancel();return;}
    if(busy)return;
    if(!state.canControl || performance.now()-lastGood>750){cancel();return;}
    const cap=(v,range)=>Math.max(range.min,Math.min(range.max,v));
    const v={vx:cap(x,limits.vx_mps),vy:cap(y,limits.vy_mps),vyaw:cap(yaw,limits.vyaw_radps)};
    const nonzero=Object.values(v).some(Boolean);
    const stop=moving&&!nonzero,epoch=arm;
    moving=nonzero;busy=true;
    try{await command(stop?'sport/stop':'sport/move',stop?{}:v);}
    catch(e){if(epoch===arm){cancel(false);showError(e);}}
    finally{busy=false;}
  }
  setInterval(poll,180);
  return {state,connect,disconnect,action,input,cancel};
})();
