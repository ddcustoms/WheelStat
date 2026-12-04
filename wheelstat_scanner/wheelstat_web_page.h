#pragma once
// WheelStat web page, served by wheelstat_web.h at http://192.168.4.1/ when "web on".
//
// One file with no external resources (a phone on the WheelStat network has no internet). It is a
// copy of the touchscreen UI in wheelstat_gui.h / wheelstat_gui_menu.h: the same tyre view, alarm
// bar, close-up with alarm banner, menu tabs, scan results, wheel picture and setup wizard, fed by
// the same snapshot (GET /api/s, as JSON) and sending the same serial commands (POST /api/q).
// Keep the two in step: a change to a touchscreen screen belongs here too.
//
// Extra on the web page: a Console tab (POST /api/cmd runs a command and shows its output) and
// Wi-Fi / load rows on the Display tab. In portrait the vehicles drive up the screen instead of
// to the left (front at the top, left-hand tyres on the left), so a phone held upright still has
// readable tiles.
//
// All text that comes from the unit (sensor names, BLE names of devices nearby) is put on the
// page with textContent, never innerHTML.

static const char WEB_PAGE[] PROGMEM = R"WSPAGE(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#bdbdbd">
<title>WheelStat</title>
<style>
:root{--bg:#d3d3d3;--hdr:#bdbdbd;--dim:#555;--al:#d00000;--btn:#505050;--on:#34c759}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;height:100%;overflow:hidden}
body{background:var(--bg);color:#000;font:16px -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;-webkit-user-select:none;user-select:none;-webkit-text-size-adjust:100%}
#app{position:fixed;inset:0;display:flex;flex-direction:column}
.hdr{height:52px;flex:none;background:var(--hdr);display:flex;align-items:center;gap:10px;padding:0 8px 0 14px}
.hdr h1{font-size:24px;margin:0 6px 0 0;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.btn{background:var(--btn);color:#fff;border:0;border-radius:10px;font:inherit;font-size:17px;padding:0 16px;min-height:44px;cursor:pointer;white-space:nowrap;touch-action:manipulation;flex:none}
.btn:active{filter:brightness(1.35)}
.btn.red{background:var(--al)}.btn.grn{background:var(--on)}.btn.big{min-height:64px;font-size:20px;padding:0 26px}
.btn:disabled{opacity:.35;cursor:default}
.sp{flex:1}
#pager{display:flex;align-items:center;gap:8px;font-size:18px;white-space:nowrap}
#trl{display:flex;align-items:center;gap:8px;font-size:18px;white-space:nowrap;flex:none}
#stat{flex:0 1 330px;min-width:0;height:44px;border-radius:8px;display:flex;align-items:center;justify-content:flex-end;padding:0 10px;font-size:17px;cursor:pointer;background:var(--hdr)}
#stat span{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#area{flex:1;position:relative;margin:8px;min-height:0}
#tiles{position:absolute;inset:0}
#empty{position:absolute;inset:0;display:flex;align-items:center;justify-content:center;text-align:center;font-size:21px;padding:20px;line-height:1.5;white-space:pre-line}
.tile{position:absolute;background:#f4f4f4;border:2px solid #000;border-radius:14px;display:flex;flex-direction:column;align-items:center;justify-content:space-evenly;padding:4px 8px;cursor:pointer;overflow:hidden;text-align:center}
.tile>div{max-width:100%;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.tile .psi{font-weight:600;line-height:1}
.grp{position:absolute;text-align:center;font-size:17px;font-weight:600;white-space:nowrap}
#bar{height:64px;flex:none;background:#fff;border-top:4px solid var(--hdr);display:flex;align-items:center;padding:0 16px;font-size:20px;cursor:pointer;min-width:0}
#bar span{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.hide{display:none!important}
.ovl{position:fixed;left:0;right:0;top:0;bottom:64px;background:rgba(0,0,0,.4);display:flex;align-items:center;justify-content:center;padding:8px}
.ovl.all{bottom:0;background:rgba(0,0,0,.5)}
.panel{background:#fff;border-radius:12px;padding:20px;max-width:100%;max-height:100%;overflow:auto}
.full{position:fixed;left:0;right:0;top:0;bottom:64px;background:var(--bg);display:flex;flex-direction:column}
.full.tall{bottom:0}
.fbody{flex:1;overflow:auto;padding:12px;display:flex;flex-direction:column;gap:10px;min-height:0}
.row{background:#fff;border-radius:10px;padding:10px 14px;display:flex;align-items:center;gap:12px;flex-wrap:wrap;min-height:64px;flex:none}
.row.click{cursor:pointer}.row.click:active{background:#eee}
.row .tt{flex:1 1 240px;min-width:0}
.row .t1{font-size:19px}.row .t2{font-size:14px;color:var(--dim);white-space:pre-line;margin-top:2px;overflow-wrap:anywhere}
.tag{font-size:18px;font-weight:600}
.note{font-size:18px;color:var(--dim);padding:4px}
.sw{position:relative;width:64px;height:36px;flex:none;display:inline-block}
.sw input{opacity:0;width:0;height:0;position:absolute}
.sw span{position:absolute;inset:0;background:#c8c8c8;border-radius:18px;transition:.2s;cursor:pointer}
.sw span:before{content:"";position:absolute;width:30px;height:30px;left:3px;top:3px;background:#fff;border-radius:50%;transition:.2s;box-shadow:0 1px 3px rgba(0,0,0,.35)}
.sw input:checked+span{background:var(--on)}
.sw input:checked+span:before{transform:translateX(28px)}
.sw input:disabled+span{opacity:.4;cursor:default}
.seg{display:inline-flex;border-radius:10px;overflow:hidden;border:2px solid var(--btn);flex:none}
.seg button{border:0;border-left:1px solid var(--btn);background:#fff;color:#000;font:inherit;font-size:17px;padding:0 18px;min-height:44px;cursor:pointer}
.seg button:first-child{border-left:0}
.seg button.on{background:var(--btn);color:#fff}
.seg.dis{opacity:.4;pointer-events:none}
.tabs{display:flex;overflow-x:auto;background:#e6e6e6;flex:none}
.tabs button{flex:1 0 auto;border:0;background:none;font:inherit;font-size:18px;padding:14px 16px;border-bottom:4px solid transparent;cursor:pointer;color:#000}
.tabs button.on{border-bottom-color:var(--btn);font-weight:600}
.tab{display:flex;flex-direction:column;gap:10px}
#toast{position:fixed;left:50%;transform:translateX(-50%);bottom:76px;background:rgba(48,48,48,.92);color:#fff;border-radius:10px;padding:14px;font-size:19px;max-width:calc(100% - 40px);z-index:9000}
.pop{width:920px;border:4px solid #000}
.banner{background:var(--al);color:#fff;border-radius:8px;padding:8px 16px;margin-bottom:12px}
.banner .bn{font-size:42px;font-weight:700;line-height:1.15;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.banner .bt{font-size:19px;overflow:hidden;text-overflow:ellipsis}
.ptl{font-size:26px;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.pv{margin:6px 0}.pv .v{font-size:48px;font-weight:600}.pv .u{font-size:24px;margin-left:14px}
.pinf{font-size:18px;line-height:1.5;white-space:pre-line;overflow-wrap:anywhere}
.pal{font-size:18px;white-space:pre-line;margin-top:10px}
.btns{display:flex;gap:12px;justify-content:flex-end;flex-wrap:wrap;margin-top:16px}
.btns.left{justify-content:flex-start}
.asp{width:980px}
.asp .t1{font-size:26px;font-weight:600}.asp .t2{font-size:15px;color:var(--dim);white-space:pre-line;margin-top:4px}
.asp svg{width:100%;height:auto;display:block;margin:10px 0;font-family:inherit}
.wh{cursor:pointer}
.cards{display:flex;gap:16px;justify-content:space-evenly;flex-wrap:wrap}
.card{background:#fff;border:2px solid var(--hdr);border-radius:14px;width:290px;max-width:100%;min-height:140px;padding:18px;text-align:center;cursor:pointer}
.card.on{border:6px solid var(--on);padding:14px}
.card .c1{font-size:26px;font-weight:600}.card .c2{font-size:17px;color:var(--dim);white-space:pre-line;margin-top:10px}
.wzh{font-size:26px;font-weight:600}.wzs{font-size:17px;color:var(--dim)}.wzt{font-size:21px;white-space:pre-line}
.wzf{display:flex;align-items:center;gap:12px;padding:12px;flex:none}
.cons{font:14px ui-monospace,Menlo,Consolas,monospace;white-space:pre-wrap;background:#111;color:#e8e8e8;border-radius:8px;padding:10px;min-height:240px;max-height:60vh;overflow:auto;-webkit-user-select:text;user-select:text;margin:0}
.inp{font:inherit;font-size:17px;padding:8px 10px;border-radius:8px;border:2px solid var(--btn);min-height:44px;flex:1 1 200px;min-width:0}
.lim{font-size:21px;width:150px;text-align:center}
@media (max-width:700px){.hdr h1{display:none}.btn{padding:0 12px;font-size:16px}#stat{font-size:14px}#bar{font-size:16px}#trl{font-size:15px;gap:6px}
.banner .bn{font-size:28px}.pv .v{font-size:40px}.panel{padding:14px}.lim{width:110px;font-size:18px}}
</style></head><body>
<div id="app">
<div class="hdr"><h1>WheelStat</h1><button class="btn" id="menuB">&#9881; Menu</button><div id="trl" class="hide"><span>Trailer</span></div><div class="sp"></div>
<div id="pager" class="hide"><button class="btn" id="prevB">&#8249;</button><span id="pgL"></span><button class="btn" id="nextB">&#8250;</button></div>
<div class="sp"></div><div id="stat"><span id="statT">Connecting...</span></div></div>
<div id="area"><div id="tiles"></div><div id="empty" class="hide"></div></div>
<div id="bar"><span id="barT">Starting...</span></div>
</div>
<div id="toast" class="hide"></div>
<script>
"use strict";
const $=id=>document.getElementById(id);
function E(tag,cls,txt,par){const e=document.createElement(tag);if(cls)e.className=cls;if(txt!=null)e.textContent=txt;if(par)par.appendChild(e);return e;}
function B(txt,cls,fn,par){const b=E('button','btn'+(cls?' '+cls:''),txt,par);b.onclick=fn;return b;}
function show(e,on){e.classList.toggle('hide',!on);}
function vis(e){return e&&!e.classList.contains('hide');}
function T(e,s){s=s==null?'':String(s);if(e.textContent!==s)e.textContent=s;}

const ALN=["HIGH PRESSURE","LOW PRESSURE","FAST PRESSURE LOSS","HIGH TEMPERATURE","LOW BATTERY","LOW SIGNAL","SENSOR ALARM FLAG","SIGNAL LOST"];
const ALW=["high","low","loss","temp","batt","signal","flag","lost"];
const LIMW=["high","low","loss","temp","batt","signal","lost"];
const LIMN=["High pressure","Low pressure","Fast pressure loss","High temperature","Low battery","Low signal","Sensor lost after"];
const LIMU=["psi","psi","psi/min","C","V","dBm","s"];
const LIMS=[1,1,.5,5,.1,5,30],LIMMIN=[5,0,.5,20,1,-120,30],LIMMAX=[150,120,30,150,4,-30,3600],LIMD=[1,1,1,0,1,0,0];
const RADIO=["BLE","433 MHz","Both"],RADIOW=["ble","433","both"],RPTM=["Off","Auto","On"],RPTW=["off","auto","on"];
const POSC=10,HOLD=4000,HOLDR=12000,ACKWAIT=5000,SCANSEC=10,MAXT=12;
const COL=['#000','#c87800','#d00000'];

// ---------------------------------------------------------------- data from the unit
let S=null,devNow=0,devAt=0,connOk=false,lastOk=0,needRender=true;
const dnow=()=>(devNow+Math.round(performance.now()-devAt))>>>0;   // the unit's millis() now
const ago=ms=>(dnow()-ms)>>>0;
const held=t=>Date.now()<(t||0);

// Commands go one after another, in order (the wizard sends several)
let chain=Promise.resolve();
function post(url,c){return fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'c='+encodeURIComponent(c)});}
function send(c){chain=chain.then(()=>post('/api/q',c)).then(r=>{if(!r.ok)throw 0;}).catch(()=>toast('Could not reach WheelStat - "'+c+'" was not sent.'));}

const pCenter=p=>p>=POSC,pAxle=p=>pCenter(p)?p-POSC+1:(p>=2?((p-2)>>1)+1:0),pRight=p=>p>=2&&!pCenter(p)&&((p-2)&1)==1;
const pMake=(a,r)=>2+(a-1)*2+(r?1:0),pMakeC=a=>POSC+a-1;
function posCode(p){return p==1?'spare':pCenter(p)?pAxle(p)+'C':p>=2?pAxle(p)+(pRight(p)?'R':'L'):'none';}
function ageTxt(ms){const s=Math.floor(ms/1000);return s<120?s+' s ago':s<7200?Math.floor(s/60)+' min ago':Math.floor(s/3600)+' h ago';}
function span(ms){const s=Math.floor(ms/1000);return s<120?s+' s':s<7200?Math.floor(s/60)+' min':Math.floor(s/3600)+' h '+(Math.floor(s/60)%60)+' min';}
function clock(ms){const s=Math.floor(ms/1000);return Math.floor(s/3600)+':'+String(Math.floor(s/60)%60).padStart(2,'0')+':'+String(s%60).padStart(2,'0');}
function clip(s,n){return s.length>n?s.slice(0,n-1)+'\u2026':s;}

const pend={};   // alarms acknowledged by a tap, hidden until the unit confirms (key -> {m, at})
function markPend(k,m){const p=pend[k]||{m:0};p.m|=m;p.at=Date.now();pend[k]=p;}
function openAl(t){let m=t.al&~t.ak&255;const p=pend[t.k];if(p)m&=~p.m;return m;}
function stale(t){return !t.sn||!t.dc||ago(t.ls)>S.stale;}
function tstate(t){return t.al?2:stale(t)?1:0;}
function newest(t,mask){let best=0,at=0;for(let b=0;b<8;b++){if(!(mask&(1<<b)))continue;if(!best||((t.at[b]-at)|0)>0){best=1<<b;at=t.at[b];}}return best;}
const bidx=bit=>31-Math.clz32(bit);
function vehName(g,up){if(g==1){if(S.veh==1)return up?'BIKE':'Bike';return up?'CAR':'Car';}if(g==2)return up?'TRAILER':'Trailer';return up?'NOT PLACED YET':'Not placed';}
function findT(k){return S.t.findIndex(t=>t.k==k);}

// ---------------------------------------------------------------- tyre layout (as uiBuildColumns)
let cols=[],pages=[],page=0,laySig='',tiles=[];
function sig(){return S.veh+'|'+S.t.map(t=>t.v+','+t.p+','+t.pk+','+t.k+','+t.lb).join(';');}
function buildCols(){
  const placed=S.t.map(t=>t.pk?1:0);cols=[];   // trailer off: no tile
  const add=(g,top,bot,mid)=>cols.push({g,top,bot,mid});
  for(const g of [1,2,0]){
    if(g){
      for(let ax=1;ax<=4;ax++){let top=-1,bot=-1,mid=-1;
        S.t.forEach((t,i)=>{if(placed[i]||t.v!=g||pAxle(t.p)!=ax)return;
          if(pCenter(t.p)){if(mid<0){mid=i;placed[i]=1;}return;}
          if(pRight(t.p)&&top<0){top=i;placed[i]=1;}
          if(!pRight(t.p)&&bot<0&&!placed[i]){bot=i;placed[i]=1;}});
        if(top>=0||bot>=0)add(g,top,bot,-1);
        if(mid>=0)add(g,-1,-1,mid);}
      let sp=[];
      S.t.forEach((t,i)=>{if(placed[i]||t.v!=g||t.p!=1)return;sp.push(i);placed[i]=1;if(sp.length==2){add(g,sp[0],sp[1],-1);sp=[];}});
      if(sp.length==1)add(g,-1,-1,sp[0]);
    }
    let pd=-1;
    S.t.forEach((t,i)=>{if(placed[i]||t.v!=g)return;placed[i]=1;if(pd<0)pd=i;else{add(g,pd,i,-1);pd=-1;}});
    if(pd>=0)add(g,pd,-1,-1);
  }
}
// Pages: keep a vehicle together when it fits, split it only when it alone is too wide
function buildPages(maxC){
  pages=[];let c=0;
  while(c<cols.length){const g=cols[c].g;let len=0;while(c+len<cols.length&&cols[c+len].g==g)len++;
    if(pages.length&&pages[pages.length-1].n+len<=maxC)pages[pages.length-1].n+=len;
    else for(let off=0;off<len;off+=maxC)pages.push({f:c+off,n:Math.min(maxC,len-off)});
    c+=len;}
  if(page>=pages.length)page=0;
}
function render(){
  needRender=false;
  const box=$('tiles');box.textContent='';tiles=[];
  if(!S.t.length||!cols.length){
    T($('empty'),S.t.length?'The trailer is off, so its tyres are not shown or checked.\n\nTurn it on with the Trailer switch at the top.'
      :'No tyres set up yet.\n\nTap \u2699 Menu > RF unit > Scan for sensors,\nthen tap a sensor in the list and the wheel it is on.');
    show($('empty'),true);show($('pager'),false);return;}
  show($('empty'),false);
  const W=$('area').clientWidth,H=$('area').clientHeight,por=H>W*1.1;
  const GAP=8,GGAP=24,LBL=28,RGAP=10;
  const along=por?H:W,minT=por?96:150;
  buildPages(Math.max(1,Math.floor((along+GAP)/(minT+GAP))));
  show($('pager'),pages.length>1);
  T($('pgL'),pages.length>1?'Page '+(page+1)+' of '+pages.length:'');
  const pg=pages[page];let groups=0;
  for(let k=0;k<pg.n;k++)if(k==0||cols[pg.f+k].g!=cols[pg.f+k-1].g)groups++;
  const grpLabel=(g,x,y,w)=>{const l=E('div','grp',vehName(g,true),box);Object.assign(l.style,{left:x+'px',top:y+'px',width:w+'px'});};
  if(!por){
    // Landscape, as on the touchscreen: driving left, top row = right-hand side
    let tw=Math.floor((W-(pg.n-1)*GAP-(groups-1)*(GGAP-GAP))/pg.n);if(tw>300)tw=300;
    const used=pg.n*tw+(pg.n-1)*GAP+(groups-1)*(GGAP-GAP);
    const th=Math.floor((H-LBL-RGAP)/2);
    let x=Math.floor((W-used)/2),gx=x;
    for(let k=0;k<pg.n;k++){const c=cols[pg.f+k];
      const first=k==0||c.g!=cols[pg.f+k-1].g;
      if(first&&k>0)x+=GGAP-GAP;if(first)gx=x;
      if(c.top>=0)mkTile(c.top,x,LBL,tw,th);
      if(c.bot>=0)mkTile(c.bot,x,LBL+th+RGAP,tw,th);
      if(c.mid>=0)mkTile(c.mid,x,LBL+Math.floor((th+RGAP)/2),tw,th);
      if(k==pg.n-1||cols[pg.f+k+1].g!=c.g)grpLabel(c.g,gx,2,x+tw-gx);
      x+=tw+GAP;}
  }else{
    // Portrait: driving up the screen, front at the top, left-hand tyres on the left
    let th=Math.floor((H-groups*LBL-(pg.n-1)*GAP-(groups-1)*(GGAP-GAP))/pg.n);if(th>240)th=240;
    let tw=Math.floor((W-RGAP)/2);if(tw>300)tw=300;
    const x0=Math.floor((W-(2*tw+RGAP))/2);
    let y=0;
    for(let k=0;k<pg.n;k++){const c=cols[pg.f+k];
      const first=k==0||c.g!=cols[pg.f+k-1].g;
      if(first){if(k>0)y+=GGAP-GAP;grpLabel(c.g,x0,y+2,2*tw+RGAP);y+=LBL;}
      if(c.bot>=0)mkTile(c.bot,x0,y,tw,th);
      if(c.top>=0)mkTile(c.top,x0+tw+RGAP,y,tw,th);
      if(c.mid>=0)mkTile(c.mid,x0+Math.floor((tw+RGAP)/2),y,tw,th);
      y+=th+GAP;}
  }
  for(const u of tiles)tileUpd(u);
}
function mkTile(ti,x,y,w,h){
  const d=E('div','tile',null,$('tiles'));
  Object.assign(d.style,{left:x+'px',top:y+'px',width:w+'px',height:h+'px',fontSize:Math.max(12,Math.min(22,h/8.5,w/9))+'px'});
  const p={};for(const n of['name','psi','unit','info','st'])p[n]=E('div',n,null,d);
  p.psi.style.fontSize=Math.max(22,Math.min(48,h/4,w/3.6))+'px';
  d.onclick=()=>{const t=S.t[ti];if(t)popOpen(t.k);};
  tiles.push({ti,d,p,st:-1});
}
function tileUpd(u){
  const t=S.t[u.ti];if(!t)return;const st=tstate(t);
  if(st!=u.st){u.st=st;const c=COL[st];Object.assign(u.d.style,{borderColor:c,borderWidth:(st==2?5:2)+'px',background:st==2?'#ffe0e0':'#f4f4f4',color:c});}
  const p=u.p;T(p.name,t.lb);
  if(t.dc&&t.psi!=null){T(p.psi,t.psi.toFixed(1));T(p.unit,'psi  '+(t.psi*0.0689476).toFixed(2)+' bar');
    let b='';if(t.bp!=null)b='   '+t.bp.toFixed(0)+'%';else if(t.bv!=null)b='   '+t.bv.toFixed(1)+' V';T(p.info,t.tc+' C'+b);}
  else{T(p.psi,'--.-');T(p.unit,'psi');T(p.info,t.sn?'not decoded':'');}
  let s;if(t.al)s=ALN[bidx(newest(t,t.al))];else if(!t.sn)s='not heard yet';else{const a=ageTxt(ago(t.ls));s=stale(t)?'STALE '+a:a;}
  T(p.st,s);
}
$('prevB').onclick=()=>{if(pages.length<2)return;page=(page+pages.length-1)%pages.length;render();};
$('nextB').onclick=()=>{if(pages.length<2)return;page=(page+1)%pages.length;render();};
addEventListener('resize',()=>{if(S)render();});

// ---------------------------------------------------------------- alarm bar
function barUpd(){
  let best=-1,bit=0,at=0,open=0,active=0;
  S.t.forEach((t,i)=>{if(t.pk)return;for(let b=0;b<8;b++)if(t.al&(1<<b))active++;
    const m=openAl(t);for(let b=0;b<8;b++){if(!(m&(1<<b)))continue;open++;if(best<0||((t.at[b]-at)|0)>0){best=i;bit=1<<b;at=t.at[b];}}});
  let s='',col='#000';
  if(best>=0){const t=S.t[best],b=bidx(bit);
    s=t.ti+': '+ALN[b]+' - '+t.tx[b]+(open>1?'   (+'+(open-1)+' more, tap for the list)':'   (tap for the list)');col='#d00000';}
  else if(!S.mon){s='Monitoring is OFF - alarms are not being checked';col='#c87800';}
  else if(active)s='No new alarms   ('+active+' acknowledged, still active - tap to see them)';
  else if(S.t.length)s='All tyres OK';
  T($('barT'),s);$('barT').style.color=col;$('bar').style.borderTopColor=best>=0?'#d00000':'#bdbdbd';
}
$('bar').onclick=()=>{if(S&&S.t.some(t=>!t.pk&&t.al))alOpen();};

// ---------------------------------------------------------------- active alarm list (tap the alarm bar)
// Every active alarm, newest first; tap one to acknowledge it. Rebuilt only when the set of alarms
// changes (so it keeps its scroll position); ages and acknowledged states are updated in place.
let al=null,alSig='';
function alItems(){const L=[];S.t.forEach(t=>{if(t.pk)return;for(let b=0;b<8;b++)if(t.al&(1<<b))L.push({t,bit:1<<b,at:t.at[b]});});
  L.sort((a,b)=>(b.at-a.at)|0);return L;}
function alOpen(){
  if(!al){al=full('Active alarms',()=>show(al,false));
    al.all=B('Acknowledge all','red',()=>{send('ack');S.t.forEach(t=>{const m=openAl(t);if(m&&!t.pk)markPend(t.k,m);});
      if(S.sf)statAckUntil=Date.now()+ACKWAIT;alUpd();barUpd();});
    al.h.insertBefore(al.all,al.h.lastChild);   // before Close
    al.list=E('div','fbody',null,al);}
  alSig=null;front(al);alUpd();al.list.scrollTop=0;
}
function alUpd(){
  if(!al||!vis(al)||!S)return;
  const L=alItems(),sg=L.map(x=>x.t.k+'/'+x.bit).join(',');
  if(sg!==alSig){alSig=sg;const box=al.list;box.textContent='';al.rows=[];
    if(!L.length)E('div','note','No active alarms.',box);
    for(const x of L){const r=row(box,x.t.ti+' - '+ALN[bidx(x.bit)],'');r.classList.add('click');
      r.tag=E('div','tag',null,r);r.k=x.t.k;r.bit=x.bit;
      r.onclick=()=>{const i=findT(r.k);if(i<0)return;const t=S.t[i];if(!(openAl(t)&r.bit))return;
        send('ack '+t.i+' '+ALW[bidx(r.bit)]);markPend(t.k,r.bit);alUpd();barUpd();};
      al.rows.push(r);}}
  let any=false;
  for(const r of al.rows){const i=findT(r.k);if(i<0)continue;const t=S.t[i],b=bidx(r.bit),open=(openAl(t)&r.bit)!=0;any=any||open;
    T(r.s,t.tx[b]+'.  Raised '+ageTxt(ago(t.at[b]))+'.');T(r.tag,open?'Tap to acknowledge':'Acknowledged');
    r.tag.style.color=open?'#d00000':'#555';r.querySelector('.t1').style.color=open?'#d00000':'#000';}
  show(al.all,any);
}

// ---------------------------------------------------------------- header status (flashes on an RF unit / repeater fault)
let statAckUntil=0;
function statFlash(){return S&&S.sf&&!held(statAckUntil);}
function statUpd(){
  const e=$('stat'),tx=$('statT'),blink=Math.floor(Date.now()/500)&1;
  if(!connOk&&Date.now()-lastOk>4000){T(tx,'No connection to WheelStat');e.style.background=blink?'#d00000':'#ffc0c0';tx.style.color=blink?'#fff':'#d00000';return;}
  if(!S)return;
  T(tx,S.st);const f=statFlash(),on=f&&blink;
  e.style.background=on?'#d00000':(f?'#ffc0c0':'#bdbdbd');
  tx.style.color=on?'#fff':(S.se?'#d00000':(S.sw?'#c87800':'#000'));
}
$('stat').onclick=()=>{
  if(!S)return;
  if(statFlash()){send('ack status');statAckUntil=Date.now()+ACKWAIT;statUpd();return;}
  if(S.st.indexOf('RF unit')>=0)mnOpen(1);else if(S.st.indexOf('Repeater')>=0)mnOpen(2);else mnOpen(0);
};

// ---------------------------------------------------------------- trailer switch (car + trailer only)
// On at once; off asks first, because it stops the trailer's alarms
let trHold=0;
const trSw=sw($('trl'),on=>{
  if(on){send('trailer on');trHold=Date.now()+HOLD;return;}
  trSw.checked=true;   // stays on until the box is answered
  confirmBox('Trailer unhitched?\nIts tyres are kept but no longer shown or checked, and the repeater is not used, until you turn the trailer back on.',
    'Turn off','trailer off',()=>{trHold=Date.now()+HOLD;trSw.checked=false;});
});
function trUpd(){show($('trl'),S.veh==3);if(!held(trHold))trSw.checked=!!S.tr;}

// ---------------------------------------------------------------- stacking, toast, confirm
let zTop=100;
function front(o){show(o,true);o.style.zIndex=++zTop;}
let toastUntil=0;
function toast(s){const t=$('toast');T(t,s);show(t,true);toastUntil=Date.now()+5000;}
let cf=null;
function confirmBox(text,yes,cmd,after){
  if(!cf){cf=E('div','ovl all hide',null,document.body);const p=E('div','panel',null,cf);p.style.width='640px';
    cf.t=E('div',null,null,p);cf.t.style.cssText='font-size:22px;white-space:pre-line';
    const b=E('div','btns',null,p);B('Cancel','',()=>show(cf,false),b);cf.y=B('','red',null,b);}
  T(cf.t,text);T(cf.y,yes);
  cf.y.onclick=()=>{show(cf,false);if(cmd)send(cmd);if(after)after();};
  front(cf);cf.style.zIndex=5000;
}

// ---------------------------------------------------------------- close-up (opens by itself on a new alarm)
let pop=null,popKey='',popAlarmed=false;
function popMake(){
  pop=E('div','ovl hide',null,document.body);pop.onclick=e=>{if(e.target==pop)popClose();};
  const p=E('div','panel pop',null,pop);pop.p=p;
  pop.ban=E('div','banner',null,p);pop.bn=E('div','bn',null,pop.ban);pop.bt=E('div','bt',null,pop.ban);
  pop.tl=E('div','ptl',null,p);const v=E('div','pv',null,p);pop.v=E('span','v',null,v);pop.u=E('span','u',null,v);
  pop.inf=E('div','pinf',null,p);pop.al=E('div','pal',null,p);
  const b=E('div','btns',null,p);
  pop.ack=B('Acknowledge','red',()=>{const i=findT(popKey);if(i<0)return;const t=S.t[i],m=openAl(t);if(!m)return;send('ack '+t.i);markPend(t.k,m);popUpd();barUpd();},b);
  B('Close','',popClose,b);
}
function popClose(){if(pop)show(pop,false);popKey='';popAlarmed=false;}
function popOpen(k){if(!pop)popMake();popKey=k;popAlarmed=false;front(pop);popUpd();}
function popUpd(){
  if(!pop||!popKey||!vis(pop))return;
  const i=findT(popKey);if(i<0){popClose();return;}
  const t=S.t[i];
  if(popAlarmed&&!t.al){popClose();return;}   // back in range: the alarm pop-up closes by itself
  if(t.al)popAlarmed=true;
  const st=tstate(t),col=COL[st];
  if(t.al){const bit=newest(t,t.al),b=bidx(bit);T(pop.bn,ALN[b]);T(pop.bt,t.ti+' - '+t.tx[b]+', '+ageTxt(ago(t.at[b]))+((t.ak&bit)?' (acknowledged)':''));show(pop.ban,true);}
  else show(pop.ban,false);
  show(pop.ack,openAl(t)!=0);
  pop.p.style.borderColor=col;pop.tl.style.color=col;pop.v.style.color=col;pop.u.style.color=col;
  pop.inf.style.color=st==1?'#c87800':'#000';
  T(pop.tl,t.ti);
  if(t.dc&&t.psi!=null){T(pop.v,t.psi.toFixed(1));T(pop.u,'psi   ('+(t.psi*0.0689476).toFixed(2)+' bar)');}
  else{T(pop.v,'--.-');T(pop.u,t.sn?'psi   (not decoded)':'psi');}
  const age=t.sn?ageTxt(ago(t.ls)):'not heard yet';
  const batt=t.bp!=null?t.bp.toFixed(0)+' %':(t.bv!=null?t.bv.toFixed(2)+' V':'-');
  T(pop.inf,'Temperature:  '+(t.dc?t.tc+' C':'-')+'      Battery:  '+batt+'      Signal:  '+(t.sn?t.rs+' dBm':'-')+
    '\nLast heard:  '+age+(t.sn&&stale(t)?' - STALE':'')+'  ('+t.via+')\nSensor:  '+t.fam+'  '+t.k);
  let lines=[],left=t.al;
  while(left){const bit=newest(t,left);left&=~bit;const b=bidx(bit);lines.push(ALN[b]+': '+t.tx[b]+'  (raised '+ageTxt(ago(t.at[b]))+')'+((t.ak&bit)?'  - acknowledged':''));}
  T(pop.al,t.al?lines.join('\n'):'No alarms');pop.al.style.color=t.al?'#d00000':'#000';
}

// ---------------------------------------------------------------- controls
function row(par,title,sub){const r=E('div','row',null,par);const tt=E('div','tt',null,r);E('div','t1',title,tt);r.s=E('div','t2',sub||'',tt);if(sub==null)show(r.s,false);return r;}
function sw(par,fn){const l=E('label','sw',null,par);const i=E('input',null,null,l);i.type='checkbox';E('span',null,null,l);i.onchange=()=>fn(i.checked);return i;}
function seg(par,labels,fn){const s=E('div','seg',null,par);s.btns=labels.map((L,k)=>{const b=E('button',null,L,s);b.onclick=()=>{segSet(s,k);fn(k);};return b;});return s;}
function segSet(s,k){s.btns.forEach((b,j)=>b.classList.toggle('on',j===k));}
function full(title,onClose,tall){const o=E('div','full'+(tall?' tall':'')+' hide',null,document.body);o.h=E('div','hdr',null,o);E('h1',null,title,o.h).style.display='block';E('div','sp',null,o.h);if(onClose)B('Close','',onClose,o.h);return o;}

// Repeaters heard on the air, each with a Pair button (menu and wizard)
function rptSig(){return [S.rS,S.rp,S.rl.map(r=>r.mac+r.name+r.p).join(',')].join('|');}
function rptList(box){
  box.textContent='';
  if(!S.rl.length){E('div','note','No repeater heard yet. Turn it on, wait a few seconds, then tap Search.',box);return;}
  for(const r of S.rl){const rw=row(box,r.name||'(unnamed repeater)',r.mac+'   '+r.rssi+' dBm');
    if(r.p)E('div','tag','\u2713 Paired',rw).style.color='#1e8e3e';else B('Pair','',()=>send('repeater add '+r.slot),rw);}
}

// ---------------------------------------------------------------- wheel picture: tap the wheel a sensor is on
const NS='http://www.w3.org/2000/svg';
function SV(tag,a,par){const e=document.createElementNS(NS,tag);for(const k in a)e.setAttribute(k,a[k]);if(par)par.appendChild(e);return e;}
let as=null,asKey='',asSig='';
function asClose(){if(as)show(as,false);asKey='';}
function asMake(){
  as=E('div','ovl hide',null,document.body);
  const p=E('div','panel asp',null,as);
  E('div','t1','Which wheel is this sensor on?',p);as.sub=E('div','t2',null,p);
  as.svg=SV('svg',{viewBox:'0 0 900 300'},p);
  const b=E('div','btns left',null,p);
  B('Not on a wheel','',()=>{send('place '+asKey+' none');asClose();},b);
  as.rm=B('Remove sensor','red',()=>{const i=findT(asKey);
    confirmBox('Remove '+(i>=0?S.t[i].ti:'this sensor')+' ('+asKey+')?\nIt will no longer be monitored.','Remove','remove '+asKey,asClose);},b);
  E('div','sp',null,b);B('Cancel','',asClose,b);
}
function asOpen(key,desc){
  if(!as)asMake();asKey=key;
  T(as.sub,desc+'\nTap the wheel it is fitted to. A wheel already in use (amber) moves its old sensor to \'not placed\'.');
  asBuild();front(as);
}
function asBody(x,y,w,h,r,name){SV('rect',{x,y,width:w,height:h,rx:r,fill:'#9aa4ae'},as.svg);SV('text',{x:x+8,y:28,'font-size':20},as.svg).textContent=name;}
function asWheel(veh,pos,cx,cy,w,h){
  w=w||120;h=h||60;let occ=null,mine=false;
  for(const t of S.t){if(t.v!=veh||t.p!=pos)continue;if(t.k==asKey)mine=true;else if(occ==null)occ=t.lb;}
  const g=SV('g',{class:'wh'},as.svg);
  SV('rect',{x:cx-w/2,y:cy-h/2,width:w,height:h,rx:12,fill:mine?'#34c759':(occ!=null?'#f2b33d':'#202020')},g);
  let code=posCode(pos);if(pos==1)code='Spare';else if(pCenter(pos))code=pAxle(pos)==1?'Front':'Rear';
  const fill=(mine||occ!=null)?'#000':'#fff';
  SV('text',{x:cx,y:cy-5,'text-anchor':'middle','font-size':16,fill},g).textContent=code;
  SV('text',{x:cx,y:cy+16,'text-anchor':'middle','font-size':15,fill},g).textContent=clip(mine?'this one':(occ!=null?occ:'free'),14);
  g.onclick=()=>{send('place '+asKey+' '+(veh==2?'trailer':'car')+' '+posCode(pos));asClose();};
}
function asBuild(){
  as.svg.textContent='';asSig=laySig;
  show(as.rm,findT(asKey)>=0);
  const vt=S.veh||3,spares=S.veh?S.spr:true;let ax=S.ax;if(ax<1)ax=2;if(ax>3)ax=3;
  const cy=150,top=85,bot=215;
  if(vt==1){asBody(270,132,360,36,18,'BIKE');asWheel(1,pMakeC(1),190,cy);asWheel(1,pMakeC(2),710,cy);}
  else if(vt==2){asBody(220,top,460,bot-top,36,'CAR');
    asWheel(1,pMake(1,true),310,top);asWheel(1,pMake(1,false),310,bot);asWheel(1,pMake(2,true),590,top);asWheel(1,pMake(2,false),590,bot);
    if(spares)asWheel(1,1,450,cy);}
  else{asBody(10,top,380,bot-top,36,'CAR');
    asWheel(1,pMake(1,true),100,top);asWheel(1,pMake(1,false),100,bot);asWheel(1,pMake(2,true),300,top);asWheel(1,pMake(2,false),300,bot);
    if(spares)asWheel(1,1,200,cy);
    SV('rect',{x:390,y:cy-5,width:100,height:10,fill:'#9aa4ae'},as.svg);
    asBody(490,top,400,bot-top,12,'TRAILER');
    const xs=ax==1?[740]:(ax==2?[690,815]:[625,740,845]),w=ax==3?110:120;
    for(let a=1;a<=ax;a++){asWheel(2,pMake(a,true),xs[a-1],top,w);asWheel(2,pMake(a,false),xs[a-1],bot,w);}
    if(spares)asWheel(2,1,560,cy,110);}
  SV('text',{x:4,y:292,'font-size':20,fill:'#555'},as.svg).textContent='\u25c0 Front';
}
function asFresh(){if(as&&asKey&&vis(as)&&asSig!=laySig)asBuild();}

// ---------------------------------------------------------------- scan results
let sc=null,scBusy=false,scStart=0,scSeq=0,scShown=null,scHoldF=0;
function scOpen(start){
  if(!sc){sc=full('Find sensors',()=>show(sc,false));
    const top=E('div','row',null,sc);top.style.margin='12px 12px 0';
    sc.info=E('div','tt',null,top);sc.info.style.fontSize='18px';
    E('div',null,'Show every BLE device',top).style.cssText='font-size:15px;width:110px';
    sc.all=sw(top,on=>{send('filter '+(on?'off':'on'));scHoldF=Date.now()+HOLD;});
    sc.again=B('\u27f3 Scan','',()=>{if(!scBusy)scGo();},top);
    sc.list=E('div','fbody',null,sc);}
  front(sc);
  if(start&&!scBusy)scGo();else scShown=null;
  scTick(true);
}
function scGo(){send('scan '+SCANSEC);scBusy=true;scStart=Date.now();scSeq=S.fSeq;sc.list.textContent='';scShown=null;}
function scList(){
  sc.list.textContent='';scShown=S.fSeq+'|'+laySig;
  S.f.forEach(f=>{
    let t;if(f.s>=0&&S.t[f.s])t=S.t[f.s].ti;else if(f.tp)t='New TPMS sensor'+(f.n?' - '+f.n:'');else t=f.n||'Unknown device';
    const r=row(sc.list,t,f.r+' via '+f.via+'    '+f.k+'    '+f.rssi+' dBm    '+f.fam);r.classList.add('click');
    const tag=E('div','tag',f.s>=0?'In use \u203a':(f.tp?'NEW \u203a':'\u203a'),r);tag.style.color=f.s>=0?'#1e8e3e':(f.tp?'#d00000':'#555');
    r.onclick=()=>asOpen(f.k,f.r+'  '+f.k+'   '+f.fam+'   '+(f.n?'"'+f.n+'"':''));
  });
}
function scTick(fresh){
  if(!sc||!vis(sc)||!S)return;
  if(scBusy){if(S.fSeq!=scSeq)scBusy=false;else if(Date.now()-scStart>(SCANSEC+25)*1000){scBusy=false;T(sc.info,'The scan did not finish - tap Scan to try again.');}}
  if(scBusy){const el=Math.floor((Date.now()-scStart)/1000),left=el<SCANSEC?SCANSEC-el:0;
    T(sc.info,left?'Scanning... '+left+' s left. Sensors that sleep wake up when the tyre pressure changes or the wheel turns.':'Finishing the scan...');}
  else if(fresh||scShown===null){
    if(scShown!==S.fSeq+'|'+laySig)scList();
    let s;if(S.fSeq==0)s='Tap Scan to listen for sensors for '+SCANSEC+' s.';
    else if(!S.f.length)s='Nothing found. Check the radios (RF unit tab) and that the sensors are awake, then scan again.';
    else if(S.fTot>S.f.length)s='Found '+S.fTot+' (showing the first '+S.f.length+'). Tap one to choose its wheel.';
    else s='Found '+S.f.length+'. Tap one to choose its wheel.';
    T(sc.info,s);}
  T(sc.again,scBusy?'Scanning':'\u27f3 Scan');sc.again.disabled=scBusy;
  if(!held(scHoldF))sc.all.checked=!S.filt;
}

// ---------------------------------------------------------------- setup wizard
let wz=null,wzStep=0,wzType=3,wzAxles=2,wzRadio=1,wzRptRadio=1,wzSpares=true,wzRpt=false,wzLimits=true,wzSeen=null,wzRptBox=null,wzRptInfo=null,wzRptSig='';
const WZN=4;
function wzWord(t){return t==1?'bike':(t==2?'car':'car+trailer');}
// The repeater is only used with a trailer: a car or bike set-up leaves its setting (and pairing) alone
function wzUsesRpt(){return wzType==3&&wzRpt;}
function wzApply(){
  if(wzType==3)send('vehicle '+wzWord(wzType)+' '+wzAxles+' '+(wzSpares?'spare':'nospare'));
  else send('vehicle '+wzWord(wzType)+' '+(wzSpares&&wzType!=1?'spare':'nospare'));
  if(wzType==3)send('repeater '+(wzRpt?'auto':'off'));
  send('radio '+RADIOW[(wzRadio-1)%3]);
  send('filter on');
  if(wzLimits)send('limit default');
  if(S.t.length)send('monitor on');
  if(wzUsesRpt()&&S.rp)send('rpt radio '+RADIOW[(wzRptRadio-1)%3]);
}
function wzClose(){if(wz)show(wz,false);wzRptBox=null;wzRptInfo=null;}
function wzOpen(){
  if(!wz){wz=full('Setup',null,true);
    wz.skip=B('Skip','',()=>{if(S.veh==0)send('vehicle '+wzWord(wzType));wzClose();},wz.h);
    wz.body=E('div','fbody',null,wz);
    const f=E('div','wzf',null,wz);
    wz.back=B('\u2039 Back','big',()=>{if(wzStep>0){wzStep--;wzBuild();}},f);
    wz.step=E('div','sp',null,f);wz.step.style.cssText='text-align:center;font-size:18px;color:#555';
    wz.next=B('Next \u203a','big grn',()=>{if(wzStep==3)wzApply();if(wzStep<WZN){wzStep++;wzBuild();}},f);}
  const anyTrailer=S.t.some(t=>t.v==2);
  wzType=S.veh||3;wzAxles=(S.ax>=1&&S.ax<=3)?S.ax:2;wzSpares=S.veh?S.spr:true;
  wzRpt=S.rm!=0||S.rp||anyTrailer||wzType==3;
  wzRadio=(S.radio>=1&&S.radio<=3)?S.radio:1;wzRptRadio=(S.rR>=1&&S.rR<=3)?S.rR:1;wzLimits=S.veh==0;
  wzStep=0;wzBuild();front(wz);
}
function wzHead(text,sub){E('div','wzh',text,wz.body);if(sub)E('div','wzs',sub,wz.body);}
function wzCard(par,title,sub,type){const c=E('div','card'+(wzType==type?' on':''),null,par);E('div','c1',title,c);E('div','c2',sub,c);
  c.onclick=()=>{wzType=type;if(type==3)wzRpt=true;wzBuild();};}
function wzBuild(){
  const b=wz.body;b.textContent='';wzRptBox=null;wzRptInfo=null;
  if(wzStep==0){wzHead('What are you monitoring?');
    const cards=E('div','cards',null,b);
    wzCard(cards,'Bike','2 tyres',1);wzCard(cards,'Car','4 tyres\n(+ spare)',2);wzCard(cards,'Car + trailer','caravan, camper,\nboat trailer',3);
    if(wzType==3)segSet(seg(row(b,'Trailer axles'),['1 axle','2 axles','3 axles'],k=>wzAxles=k+1),wzAxles-1);
    if(wzType!=1)sw(row(b,'Spare tyres have sensors'),on=>wzSpares=on).checked=wzSpares;}
  else if(wzStep==1&&wzType!=3)wzHead('No repeater needed','The repeater is only used with a trailer, so it stays off for a car or a bike. If one is paired, the pairing is kept for when you set up a trailer.');
  else if(wzStep==1){wzHead('Is there a WheelStat repeater?','The repeater sits in the trailer and passes the trailer\'s tyres on to this display.');
    segSet(seg(row(b,'Repeater fitted'),['No','Yes'],k=>{wzRpt=k==1;wzBuild();}),wzRpt?1:0);
    if(wzRpt){const pr=row(b,'Pair it','');wzRptInfo=pr.s;
      B('\u27f3 Search','',()=>{send('repeater scan');T(wzRptInfo,'Searching for 7 s...');},pr);
      wzRptBox=E('div','tab',null,b);wzRptSig='';wzFresh();}}
  else if(wzStep==2){wzHead('Which radios do the sensors use?','BLE: most clip-on and internal Bluetooth sensors. 433 MHz: sensors that need the CC1101 receiver. Both listens on both (433 MHz needs a CC1101 fitted).');
    segSet(seg(row(b,S.link?'Car sensors (RF unit)':'Car sensors'),RADIO,k=>wzRadio=k+1),wzRadio-1);
    if(wzUsesRpt())segSet(seg(row(b,'Trailer sensors (repeater)',S.rp?null:'The repeater is set once it is paired (Menu > Repeater).'),RADIO,k=>wzRptRadio=k+1),wzRptRadio-1);}
  else if(wzStep==3){wzHead('Ready to save');
    let s=wzType==1?'Bike':(wzType==2?'Car':'Car + trailer');
    if(wzType==3)s+=' (trailer with '+wzAxles+' axle'+(wzAxles>1?'s':'')+')';
    if(wzType!=1)s+=', '+(wzSpares?'spare tyres':'no spare tyres');
    s+='\nRepeater: '+(wzType!=3?'not used (no trailer)':(wzRpt?(S.rp?'yes, paired':'yes (pair it later)'):'none'))+'\nRadios: '+RADIO[(wzRadio-1)%3];
    if(wzUsesRpt())s+=' on the car, '+RADIO[(wzRptRadio-1)%3]+' on the repeater';
    s+='\nTPMS filter on, monitoring on once sensors are placed.';
    E('div','wzt',s,b);
    sw(row(b,'Reset the alarm limits to the defaults','45 psi high, 28 psi low, 3 psi/min loss, 70 C, low battery, -90 dBm, lost after 180 s.'),on=>wzLimits=on).checked=wzLimits;}
  else{wzHead('Setup saved','Look for the tyre sensors now? Tap each sensor in the results, then the wheel it is on. You can do this later from Menu > RF unit > Scan.');
    const r=E('div','btns',null,b);r.style.justifyContent='center';r.style.gap='40px';
    B('Yes, scan now','big grn',()=>{wzClose();scOpen(true);},r);B('Not now','big',wzClose,r);}
  show(wz.back,wzStep>0&&wzStep<WZN);show(wz.next,wzStep<WZN);show(wz.skip,wzStep<WZN);
  T(wz.next,wzStep==3?'Save':'Next \u203a');T(wz.step,wzStep<WZN?'Step '+(wzStep+1)+' of '+WZN:'');
}
function wzCheck(){if(wzSeen===null){wzSeen=S.wiz;if(S.veh==0)wzOpen();return;}if(S.wiz!=wzSeen){wzSeen=S.wiz;wzOpen();}}
function wzFresh(){
  if(!wz||!vis(wz))return;
  if(wzRptInfo&&(wzRptInfo.textContent.indexOf('Searching')!=0||S.rp))
    T(wzRptInfo,S.rp?'Paired with '+(S.rn||'repeater')+' ('+S.rmac+')':'Not paired yet. Turn the repeater on, tap Search, then Pair.');
  if(wzRptBox){const s=rptSig();if(s!=wzRptSig){wzRptSig=s;rptList(wzRptBox);if(wzRptInfo&&wzRptInfo.textContent.indexOf('Searching')==0)T(wzRptInfo,'');}}
}

// ---------------------------------------------------------------- menu
let mn=null,mnTab=0;const hold={};
const lim={v:[],dirty:[],touch:[],hold:[],init:false};
function mnOpen(tab){
  if(!mn)mnMake();
  if(tab>=0)mnShow(tab);
  front(mn);lim.init=false;mn.logShown=-1;mn.sensSig='';mn.rptSig='';mnRefresh();
}
function mnShow(k){mnTab=k;mn.tabs.forEach((b,j)=>{b.classList.toggle('on',j==k);show(mn.pages[j],j==k);});mnRefresh();if(k==0)loadFetch();}
function mnMake(){
  mn=full('\u2699 Menu',()=>show(mn,false));
  const bar=E('div','tabs',null,mn),body=E('div','fbody',null,mn);
  const names=['Display','RF unit','Repeater','Sensors','Limits','Log','Console'];
  mn.tabs=names.map((n,k)=>{const b=E('button',null,n,bar);b.onclick=()=>mnShow(k);return b;});
  mn.pages=names.map(()=>E('div','tab hide',null,body));
  const P=mn.pages;let r;
  // Display
  r=row(P[0],'Monitoring','Checks the tyres and raises alarms. Starts by itself at power-up once sensors are placed.');
  mn.mon=sw(r,on=>{send('monitor '+(on?'on':'off'));hold.mon=Date.now()+HOLD;});
  r=row(P[0],'Vehicle','');mn.veh=r.s;B('Setup wizard','',wzOpen,r);
  r=row(P[0],'Sensors','');mn.sens=r.s;B('Remove all','red',()=>confirmBox('Remove ALL sensors?\nEvery tyre has to be scanned and placed again.','Remove all','clear'),r);
  r=row(P[0],'Web page (Wi-Fi)','');mn.wifi=r.s;
  B('Password','',()=>{const p=prompt('New Wi-Fi password for WheelStat (8 to 60 characters, no spaces).\nEvery phone has to join again with it.');
    if(p==null)return;if(p.length<8||p.length>60||/[^\x21-\x7e]/.test(p)){toast('The password needs 8 to 60 characters and no spaces.');return;}
    confirmBox('Change the Wi-Fi password?\nThis page loses its connection; join again with the new password.','Change','web pass '+p);},r);
  B('Turn off','red',()=>confirmBox('Turn the web page off?\nThis page stops working. Turn it on again from the touchscreen (Menu > Display) or with the serial command web on.','Turn off','web off'),r);
  r=row(P[0],'Load','');mn.load=r.s;
  r=row(P[0],'About','');mn.about=r.s;
  // RF unit
  mn.rf=row(P[1],'Receiver','').s;
  mn.radio=seg(row(P[1],'Radios','What the car\'s receiver listens on. Saved here; the RF unit follows it.'),RADIO,k=>{send('radio '+RADIOW[k]);hold.radio=Date.now()+HOLD;});
  mn.filt=sw(row(P[1],'TPMS filter','On: only recognised TPMS sensors. Off: every BLE device, to find an unknown sensor (it keeps the link busy, so turn it back on afterwards).'),
    on=>{send('filter '+(on?'on':'off'));hold.filt=Date.now()+HOLD;});
  B('\u27f3 Scan','',()=>scOpen(true),row(P[1],'Find sensors','Listens for 10 s on the RF unit and the repeater, then lists what it heard.'));
  // Repeater
  mn.rpt=row(P[2],'Repeater','').s;
  mn.rmode=seg(row(P[2],'Use the repeater','Off: car only.  Auto: used whenever it is heard.  On: always expected, warns when it is lost.'),RPTM,
    k=>{send('repeater '+RPTW[k]);hold.rmode=Date.now()+HOLD;});
  r=row(P[2],'Pairing','');mn.pair=r.s;
  B('\u27f3 Search','',()=>{send('repeater scan');hold.search=Date.now()+9000;mnRefresh();},r);
  mn.unpair=B('Unpair','',()=>confirmBox('Forget the paired repeater?\nThe trailer\'s tyres are not received until a repeater is paired again.','Unpair','repeater unpair'),r);
  mn.rlist=E('div','tab',null,P[2]);
  mn.rradio=seg(row(P[2],'Repeater radios','What the repeater listens on (sent to it; needs it in range).'),RADIO,k=>{send('rpt radio '+RADIOW[k]);hold.rradio=Date.now()+HOLDR;});
  mn.rfilt=sw(row(P[2],'Repeater TPMS filter','Off forwards every BLE device the repeater hears (only to find a sensor).'),
    on=>{send('rpt filter '+(on?'on':'off'));hold.rfilt=Date.now()+HOLDR;});
  // Sensors
  B('\u27f3 Scan','',()=>scOpen(true),row(P[3],'Find sensors','Tap a sensor below to move it to another wheel or remove it.'));
  mn.slist=E('div','tab',null,P[3]);
  // Limits
  mn.lv=[];mn.ls=[];
  for(let i=0;i<7;i++){
    r=row(P[4],LIMN[i],'Alarm when '+(i==0||i==3?'above':(i==2?'losing faster than':(i==6?'not heard for':'below'))));
    B('\u2212','',()=>limStep(i,-1),r);mn.lv[i]=E('div','lim',null,r);B('+','',()=>limStep(i,1),r);
    mn.ls[i]=sw(r,on=>limToggle(i,on));}
  // Log
  B('Clear','',()=>confirmBox('Clear the alarm log?','Clear','log clear'),row(P[5],'Alarm log','Alarms and unit faults since start-up (newest first, last 40). Cleared at restart.'));
  mn.log=E('div','tab',null,P[5]);
  // Console (web page only)
  r=row(P[6],'Console','Runs a serial command on the display unit and shows what it prints. rf <command> and rpt <command> reach the RF unit and the repeater.');
  r=E('div','row',null,P[6]);
  mn.cin=E('input','inp',null,r);mn.cin.type='text';mn.cin.placeholder='command, e.g. sensors';mn.cin.autocapitalize='off';mn.cin.spellcheck=false;
  mn.crun=B('Run','',()=>consRun(mn.cin.value),r);
  mn.cin.onkeydown=e=>{if(e.key=='Enter')consRun(mn.cin.value);};
  r=E('div','row',null,P[6]);
  for(const c of['sensors','alarms','rfunit','repeater','radio','load','help'])B(c,'',()=>consRun(c),r);
  mn.cout=E('pre','cons',null,P[6]);
  mnShow(0);
}
let consBusy=false;
async function consRun(c){
  c=c.trim();if(!c||consBusy)return;consBusy=true;mn.crun.disabled=true;mn.cin.value='';
  const o=mn.cout;o.textContent+=(o.textContent?'\n':'')+'> '+c+'   (running...)\n';o.scrollTop=o.scrollHeight;
  try{const r=await post('/api/cmd',c);o.textContent+=await r.text();}catch(e){o.textContent+='No answer from WheelStat.\n';}
  if(o.textContent.length>60000)o.textContent=o.textContent.slice(-40000);
  o.scrollTop=o.scrollHeight;consBusy=false;mn.crun.disabled=false;
}
function limShow(i){const v=lim.v[i];T(mn.lv[i],v==null?'off':v.toFixed(LIMD[i])+' '+LIMU[i]);mn.ls[i].checked=v!=null;}
function limStep(i,dir){let v=lim.v[i];if(v==null)return;v=Math.min(LIMMAX[i],Math.max(LIMMIN[i],Math.round((v+dir*LIMS[i])*100)/100));lim.v[i]=v;lim.dirty[i]=true;lim.touch[i]=Date.now();limShow(i);}
function limToggle(i,on){
  if(on){let d=S.limDef[i];if(d==null)d=(LIMMIN[i]+LIMMAX[i])/2;lim.v[i]=d;send('limit '+LIMW[i]+' '+d.toFixed(LIMD[i]));}
  else{lim.v[i]=null;send('limit '+LIMW[i]+' off');}
  lim.dirty[i]=false;lim.hold[i]=Date.now()+HOLD;limShow(i);
}
function radioTxt(mode,ok,bit){if(!(mode&bit))return 'off';return ok?'OK':(bit==1?'FAULT':'NOT RUNNING');}
let loadTxt='',loadAt=0;
async function loadFetch(){
  if(Date.now()-loadAt<4000)return;loadAt=Date.now();
  try{const j=await(await fetch('/api/load',{cache:'no-store'})).json();
    const cpu=j.cpu.filter(v=>v!=null).map(v=>v+'%').join(' / ');
    loadTxt=(cpu?'CPU '+cpu+' (worst '+j.cpuPk.join(' / ')+'%). ':'')+'Free memory '+Math.round(j.heap/1024)+' KB (lowest '+(j.heapMin!=null?Math.round(j.heapMin/1024):'-')+' KB). '+
      'Slowest page '+j.webMs+' ms. Type load in the Console for details.';
  }catch(e){}
  if(mn)T(mn.load,loadTxt||'-');
}
function mnRefresh(){
  if(!mn||!vis(mn)||!S)return;const v=S;let s;
  // Display
  if(!held(hold.mon))mn.mon.checked=v.mon;
  if(v.veh==0)s='Not set up yet - run the setup wizard.';else if(v.veh==1)s='Bike (front and rear tyre).';
  else{s=v.veh==2?'Car':'Car + trailer';if(v.veh==3)s+=', trailer with '+v.ax+' axle'+(v.ax>1?'s':'');s+=', '+(v.spr?'spare tyres with sensors':'no spare tyre sensors')+'.';
    if(v.veh==3)s+='\nTrailer '+(v.tr?'on':'OFF: its tyres are not shown or checked')+' (the Trailer switch at the top of the main screen).';}
  T(mn.veh,s);
  T(mn.sens,v.t.length+' tyre sensor'+(v.t.length==1?'':'s')+' monitored (max '+MAXT+'). Placed and named in the Sensors tab.');
  T(mn.wifi,'On. Network "WheelStat", '+v.web.cl+' phone'+(v.web.cl==1?'':'s')+' connected (max 2). Address http://192.168.4.1/');
  T(mn.about,'Running for '+span(v.up*1000)+'. '+(v.link?'Tyres are received by the RF unit (RS485) and the repeater (ESP-NOW).':'Tyres are received by this unit\'s own radios and the repeater (ESP-NOW).'));
  if(mnTab==0)loadFetch();
  // RF unit
  if(!v.link)s='This display receives with its own radios.';
  else if(!v.rfc)s='NOT CONNECTED - check the RF unit\'s power and the RS485 wiring (A-A, B-B, GND).';
  else{s='Connected, running for '+span(v.rfUp*1000)+'.';
    if(v.rfR){s+='\nBLE '+radioTxt(v.rfR,v.rfB,1)+', 433 MHz '+radioTxt(v.rfR,v.rf4,2)+', filter '+(v.rfFo?'OFF':'on')+'.';
      s+=v.rfA==65535?'\nNo TPMS sensor heard yet.':'\n'+v.rfS+' sensor'+(v.rfS==1?'':'s')+' heard in the last minute, newest '+v.rfA+' s ago.';}}
  T(mn.rf,s);
  if(!held(hold.radio))segSet(mn.radio,(v.radio>=1&&v.radio<=3)?v.radio-1:-1);
  if(!held(hold.filt))mn.filt.checked=v.filt;
  // Repeater
  const nm=v.rn||'repeater';
  if(v.rs==0)s=v.rm==0?'Not used (Off): car only.':(v.veh==3?'Not used while the trailer is off (the Trailer switch at the top of the main screen).'
    :'Not used: the vehicle has no trailer. The pairing is kept for when it has one.');else if(v.rs==1)s='No repeater paired. Tap Search, then Pair.';
  else if(v.rs==2)s=v.rA==4294967295?nm+': paired, NOT HEARD since start-up.':nm+': paired, NOT HEARD for '+span(v.rA*1000)+'.';
  else{s=nm+': ACTIVE, heard '+v.rA+' s ago'+(v.rRssi?', link '+v.rRssi+' dBm':'')+'.';
    if(v.rR)s+='\nBLE '+radioTxt(v.rR,v.rB,1)+', 433 MHz '+radioTxt(v.rR,v.r4,2)+', filter '+(v.rFo?'OFF':'on')+'.';
    s+='\n'+v.rSn+' sensor'+(v.rSn==1?'':'s')+' heard in the last minute.';if(v.rMv)s+=' Supply '+(v.rMv/1000).toFixed(2)+' V.';}
  T(mn.rpt,s);
  if(!held(hold.rmode))segSet(mn.rmode,v.rm<=2?v.rm:-1);
  T(mn.pair,held(hold.search)?'Searching for repeaters (7 s)...':(v.rp?'Paired with '+nm+' ('+v.rmac+').':'Not paired. Turn the repeater on, tap Search, then Pair.'));
  show(mn.unpair,v.rp);
  const rs=rptSig();if(rs!=mn.rptSig){mn.rptSig=rs;rptList(mn.rlist);}
  const live=v.rs==3;mn.rradio.classList.toggle('dis',!live);mn.rfilt.disabled=!live;
  if(!held(hold.rradio))segSet(mn.rradio,(live&&v.rR>=1&&v.rR<=3)?v.rR-1:-1);
  if(!held(hold.rfilt))mn.rfilt.checked=live&&!v.rFo;
  // Sensors
  if(mn.sensSig!=laySig){mn.sensSig=laySig;const L=mn.slist;L.textContent='';
    if(!v.t.length)E('div','note','No sensors yet - tap Scan.',L);
    v.t.forEach(t=>{const r=row(L,t.ti,vehName(t.v,false)+' '+(t.p?posCode(t.p):'')+(t.pk?' (trailer off)':'')+'    '+t.k+'    '+t.fam);r.classList.add('click');
      E('div','tag','\u203a',r).style.color='#555';r.onclick=()=>asOpen(t.k,t.ti+'   '+t.k+'   '+t.fam);});}
  // Limits
  for(let i=0;i<7;i++){if(!lim.dirty[i]&&!held(lim.hold[i])&&(!lim.init||lim.v[i]!==v.lim[i])){lim.v[i]=v.lim[i];limShow(i);}}
  lim.init=true;
  // Log (fetched only while its tab is open: it can be 40 rows)
  if(mnTab==5&&mn.logShown!==v.logSeq)logFetch();
}
let logBusy=false;
async function logFetch(){
  if(logBusy)return;logBusy=true;
  try{const L=await(await fetch('/api/log',{cache:'no-store'})).json();mn.logShown=L.seq;logBuild(L);}catch(e){}
  logBusy=false;
}
function logBuild(L){
  const box=mn.log;box.textContent='';
  if(!L.e.length){E('div','note','No alarms since start-up.',box);return;}
  for(let i=L.e.length-1;i>=0;i--){const e=L.e[i];
    let s=(e.d?e.d+'\n':'')+(e.ak?'Acknowledged after '+span((e.a-e.r)>>>0):'Not acknowledged')+(e.cl?'   |   cleared after '+span((e.c-e.r)>>>0):'   |   STILL ACTIVE');
    const r=row(box,clock(e.r)+'   '+e.who+' - '+e.what,s);r.querySelector('.t1').style.color=e.cl?'#000':'#d00000';}
}
function mnTick(){
  const now=Date.now();
  for(let i=0;i<7;i++)if(lim.dirty[i]&&now-lim.touch[i]>900){lim.dirty[i]=false;lim.hold[i]=now+HOLD;send('limit '+LIMW[i]+' '+lim.v[i].toFixed(LIMD[i]));}
}
$('menuB').onclick=()=>mnOpen(-1);

// ---------------------------------------------------------------- snapshot in, screen out
let prevAl={},noteSeen=null;
function onSnap(j){
  S=j;devNow=j.now>>>0;devAt=performance.now();connOk=true;lastOk=Date.now();
  const sg=sig();if(sg!=laySig){laySig=sg;buildCols();needRender=true;}
  for(const k in pend){const i=findT(k);if(i>=0){const t=S.t[i];pend[k].m&=~(t.ak|(~t.al&255));}
    if(i<0||Date.now()-pend[k].at>ACKWAIT||!pend[k].m)delete pend[k];}
  if(!S.sf)statAckUntil=0;
  trUpd();
  // A new alarm opens the close-up of that tyre (the newest if several) and shows its page
  let popI=-1,popAt=0;
  S.t.forEach((t,i)=>{const added=t.al&~(prevAl[t.k]||0)&~t.ak&255;if(!added)return;
    const at=t.at[bidx(newest(t,added))];if(popI<0||((at-popAt)|0)>0){popI=i;popAt=at;}});
  prevAl={};S.t.forEach(t=>prevAl[t.k]=t.al);
  if(needRender)render();
  if(popI>=0){pages.forEach((pg,p)=>{for(let k=0;k<pg.n;k++){const c=cols[pg.f+k];if((c.top==popI||c.bot==popI||c.mid==popI)&&p!=page){page=p;needRender=true;}}});
    if(needRender)render();popOpen(S.t[popI].k);}
  if(noteSeen===null)noteSeen=S.nSeq;else if(S.nSeq!=noteSeen){noteSeen=S.nSeq;if(S.note)toast(S.note);}
  wzCheck();
  scTick(true);asFresh();wzFresh();mnRefresh();
}
function tick(){
  statUpd();
  if(toastUntil&&Date.now()>toastUntil){show($('toast'),false);toastUntil=0;}
  if(!S)return;
  for(const u of tiles)tileUpd(u);
  barUpd();alUpd();popUpd();mnTick();scTick(false);
}
async function poll(){
  try{const r=await fetch('/api/s',{cache:'no-store'});if(!r.ok)throw 0;onSnap(await r.json());}
  catch(e){connOk=false;}
  setTimeout(poll,connOk?1000:2000);
}
setInterval(tick,250);
poll();
</script></body></html>
)WSPAGE";
