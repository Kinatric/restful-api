/* Application-level Xbox mapping. Communication is handled by the JNI SDK; this module supports offline unit testing. */
(function(root,factory){const value=factory();if(typeof module==='object'&&module.exports)module.exports=value;else root.GamepadModel=value;})(typeof globalThis!=='undefined'?globalThis:this,function(){
  class GamepadModel {
    constructor(action,notice){this.emit=action;this.notice=notice;this.buttons=new Set();this.axes={lx:0,ly:0,rx:0};this.xCandidate=false;this.neutralSince=null;this.neutralReady=false;this.previousFsm='';}
    static shape(value){if(!Number.isFinite(value))return 0;value=Math.max(-1,Math.min(1,value));if(Math.abs(value)<=.05)return 0;const u=Math.sign(value)*(Math.abs(value)-.05)/.95;return .5*u+.5*u*u*u;}
    axis(name,value){if(name in this.axes)this.axes[name]=Number.isFinite(value)?Math.max(-1,Math.min(1,value)):0;}
    button(name,down,snapshot){
      const b=this.buttons;if(b.has(name)===down)return;
      const wasDamp=b.has('LB')&&b.has('X'),wasRl=b.has('RB')&&b.has('UP');
      if(down)b.add(name);else b.delete(name);
      if(b.has('LB')||b.has('RB'))this.xCandidate=false;
      if(name==='X'){
        if(down&&!b.has('LB')&&!b.has('RB'))this.xCandidate=true;
        if(!down&&this.xCandidate){this.xCandidate=false;this.notice('The current SDK does not provide an API to switch to the ROS /cmd_vel control source');}
      }
      const damp=b.has('LB')&&b.has('X'),rl=b.has('RB')&&b.has('UP');
      if(damp&&!wasDamp){this.neutralReady=false;this.neutralSince=null;this.command(2,snapshot);return;}
      if(rl&&!wasRl){this.enterRl(snapshot);return;}
      if(down&&!b.has('LB')&&!b.has('RB')){
        if(name==='A'){
          if(!['Passive','Prepare','GetUp','Stand'].includes(snapshot.fsm)){this.notice('The current SDK does not support returning to Stand with A from this state');return;}
          this.command(0,snapshot);
        }else if(name==='B')this.command(1,snapshot);
        else if(['Y','LT','RT','SELECT','START','MODE','LEFT','RIGHT','DOWN'].includes(name))this.notice('This button is not bound in the deployed Xbox mapping');
      }
    }
    enterRl(snapshot){
      this.neutralReady=false;
      this.neutralSince=null;
      if(Object.values(this.axes).some(v=>Math.abs(v)>.05)){
        this.notice('Center both sticks before entering RL');
        return;
      }
      if(!['Stand','RL'].includes(snapshot.fsm)){
        this.notice('Stand up first and wait for the Stand state');
        return;
      }
      this.command(4,snapshot);
    }
    command(value,snapshot){
      if(![0,1,2,4].includes(value)){this.notice("No action is bound to this button");return;}
      if(!snapshot.online){this.notice('Connect to a device first');return;}
      if(!(value===2?snapshot.canStop:snapshot.canControl)){this.notice(snapshot.status||'The current motion session or control state is unavailable');return;}
      this.emit(value);
    }
    frame(now,snapshot){
      if(snapshot.fsm!==this.previousFsm){this.neutralReady=false;this.neutralSince=null;this.previousFsm=snapshot.fsm;}
      if(!snapshot.driveEnabled||!snapshot.canControl||snapshot.fsm!=='RL'){this.neutralReady=false;this.neutralSince=null;return [0,0,0];}
      if(!this.neutralReady){
        const neutral=Object.values(this.axes).every(v=>Math.abs(v)<=.05)&&this.buttons.size===0;
        if(!neutral)this.neutralSince=null;
        else if(this.neutralSince===null)this.neutralSince=now;
        else if(now-this.neutralSince>=100)this.neutralReady=true;
        return [0,0,0];
      }
      return [.5*GamepadModel.shape(this.axes.ly),-.5*GamepadModel.shape(this.axes.lx),-GamepadModel.shape(this.axes.rx)];
    }
    reset(){this.buttons.clear();this.axes={lx:0,ly:0,rx:0};this.xCandidate=false;this.neutralSince=null;this.neutralReady=false;}
  }
  return GamepadModel;
});
