const {chromium}=require('playwright'),path=require('node:path'),fs=require('node:fs'),http=require('node:http'),assert=require('node:assert/strict');
(async()=>{
const html=fs.readFileSync(path.join(__dirname,'client/index.html'));
const server=http.createServer((req,res)=>{res.writeHead(200,{'Content-Type':'text/html; charset=utf-8'});res.end(html)});
await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
const url="http://127.0.0.1:"+server.address().port+"/";
const browser=await chromium.launch({headless:true,args:['--disable-background-timer-throttling','--disable-backgrounding-occluded-windows']});
try{
 const a=await browser.newPage(),b=await browser.newPage({viewport:{width:390,height:830}});
 await a.addInitScript(()=>{
 Object.defineProperty(navigator,'clipboard',{value:{writeText:async value=>window.copied=value}});
 const bridge=new EventTarget();window.events=[];
 bridge.postMessage=value=>events.push(value);window.chrome??={};window.chrome.webview=bridge;
 navigator.mediaDevices.getDisplayMedia=async()=>{
 const canvas=document.createElement('canvas');canvas.width=1280;canvas.height=720;
 const ctx=canvas.getContext('2d');
 let i=0;
 setInterval(()=>{ctx.fillStyle='#1254bb';ctx.fillRect(0,0,1280,720);ctx.fillStyle='#ffffff';ctx.fillRect(i++%400,80,240,80)},40);
 const stream=canvas.captureStream(25);
 const video=stream.getVideoTracks()[0],original=video.getSettings.bind(video);
 video.getSettings=()=>({...original(),displaySurface:'monitor'});
 const ac=new AudioContext();const source=ac.createOscillator(),out=ac.createMediaStreamDestination();source.connect(out);source.start();stream.addTrack(out.stream.getAudioTracks()[0]);return stream
 }
 });
 for(const p of [a,b]){
 p.on('pageerror',e=>console.error(e.message));
 p.on('console',m=>{if(m.type()==='error') console.error(m.text().split('?')[0].slice(0,150))});
 p.setDefaultTimeout(7000);await p.goto(url);await p.click('[data-pane=prefs]');
 await p.fill('#server',process.env.SODA_ENDPOINT||'ws://127.0.0.1:18017/meet')
 }
 try{
 await a.click('[data-pane=connect]');
 await a.uncheck('#service');
 assert.ok(await a.isDisabled('#create') && await a.isDisabled('#preselect'));
 assert.ok(await a.isEnabled('#join'));
 await a.check('#service');
 if(process.env.SODA_TEST_EMULATOR){
  assert.match(process.env.SODA_TEST_EMULATOR,/^emulator-[0-9]+$/);
  assert.equal(await a.inputValue('#server'),'ws://127.0.0.1:18017/meet');
  await a.fill('#hostPass','Soda测试12345');
  await a.click('#preselect');
  await a.waitForFunction(()=>document.querySelector('#status').textContent.includes('等待对方输入'));
  const ticket=await a.evaluate(()=>events.findLast(v=>v.startsWith('qp ')).slice(3));
  try{
   const run=require('node:util').promisify(require('node:child_process').execFile);
   const instrument=run('adb',['-s',process.env.SODA_TEST_EMULATOR,'shell','am','instrument','-w','-e','testScreen',
    'soda-remote://v1p/'+ticket,'-e','class','com.jdjy.litebox.FileTicketTest#localScreen',
    'com.jdjy.litebox.debug.test/androidx.test.runner.AndroidJUnitRunner'],{timeout:50000,windowsHide:true});
   instrument.catch(()=>{});
   await a.waitForFunction(()=>active?.dc?.readyState==='open'&&document.querySelector('video').videoWidth>0,null,{timeout:25000});
   await a.waitForTimeout(2000);
   assert.ok(!await a.evaluate(()=>events.some(v=>v.startsWith('input '))));
   await a.click('#grant');
   await a.evaluate(()=>window.chrome.webview.dispatchEvent(new MessageEvent('message',{data:'granted'})));
   await a.waitForFunction(()=>events.includes('input 8 97 0')&&events.some(v=>v.startsWith('input 1 ')));
   await a.evaluate(()=>window.chrome.webview.dispatchEvent(new MessageEvent('message',{data:'revoked'})));
   const {stdout}=await instrument;
   if(!stdout.includes('OK (1 test)'))throw Error(stdout);
   assert.ok(!await a.evaluate(()=>events.includes('input 8 98 0')));
   console.log('Android input transport and revocation PASS');
   console.log('Android viewer received video PASS');
  }finally{await a.evaluate(()=>reset())}
 }
 for(const mode of ['deny','preselected','all','relay']){
 await a.click('[data-pane=prefs]');await a.selectOption('#policy',mode==='relay'?'relay':'all');
 for(const p of [a,b])await p.click('[data-pane=connect]');
 if(mode==='preselected'){
  await a.click('#preselect');assert.ok((await a.textContent('#status')).includes('密码'));
  await a.fill('#hostPass','Soda测试12345');await b.fill('#guestPass','Soda测试12345')
 }
 await a.click(mode==='preselected'?'#preselect':'#create');
 await a.waitForFunction(()=>document.querySelector('#status').textContent.includes('等待对方输入'),null,{timeout:7000});
 await a.click('#copyCode');
 const ticket=await a.evaluate(()=>window.copied);
 assert.equal(ticket,await a.textContent('#number'));
 assert.ok(await a.evaluate(()=>events.some(v=>v===(document.querySelector('#secure').textContent.includes('提前选屏')?'qp ':'qr ')+window.copied.replaceAll('-',''))));
 if(mode==='preselected'){
  await b.fill('#code',ticket);await b.fill('#guestPass','wrong-password');await b.click('#join');
  await b.waitForFunction(()=>document.getElementById('status').textContent.includes('配对失败'));await b.waitForSelector('#setup');
  assert.ok(!await b.isVisible('#session'));assert.equal(await a.textContent('#number'),ticket);
  await b.fill('#guestPass','Soda测试12345');console.log('incorrect password rejected PASS')
 }
 await b.fill('#code',ticket);
 await b.click('#join');
 if(mode==='preselected'){
  await b.waitForFunction(()=>document.querySelector('video').videoWidth>0,null,{timeout:30000});
  assert.equal(await a.isVisible('#consent'),false);
  assert.equal(await a.textContent('#number'),'');
  await a.uncheck('#service');await b.waitForSelector('#setup');
  assert.ok(await a.isDisabled('#create'));
  await a.check('#service');console.log('preselection, copy and stop service PASS');continue
 }
 await a.waitForSelector('#allow',{timeout:7000});
 assert.equal(await b.isVisible('#session'),false);
 if(mode==='deny'){
 await a.click('#stop');await b.waitForSelector('#setup',{timeout:5000});console.log('decline PASS');continue
 }
 await a.click('#allow');
 await b.waitForFunction(()=>document.querySelector('video').videoWidth>0 && document.querySelector('#stats').textContent.includes('往返'),null,{timeout:30000});
 const stats=await b.textContent('#stats');console.log(mode,stats);
 assert.ok(stats.includes(mode==='relay'?'中继':'直连'));
 await a.evaluate(()=>events.length=0);
 await b.click('#picture');await b.waitForTimeout(200);
 assert.equal(await a.evaluate(()=>events.some(v=>v.startsWith('input '))),false);
 await a.click('#grant');
 await a.evaluate(()=>window.chrome.webview.dispatchEvent(new MessageEvent("message",{data:"granted"})));
 await b.waitForFunction(()=>document.querySelector('#secure').textContent.includes("键鼠"));
 const previousGrant=await b.evaluate(()=>active.epoch);
 assert.ok(previousGrant>0);
 await b.click('#picture');await b.keyboard.press('a');
 await a.waitForFunction(()=>events.includes('input 8 97 0') && events.some(v=>v.startsWith('input 1 ')));
 await a.evaluate(()=>window.chrome.webview.dispatchEvent(new MessageEvent("message",{data:"revoked"})));
 await b.waitForFunction(()=>document.querySelector('#secure').textContent.includes("仅查看"));
 await b.keyboard.press('b');await b.waitForTimeout(300);
 assert.equal(await a.evaluate(()=>events.includes('input 8 98 0')),false);
 console.log("permission boundary and pointer/keyboard transport PASS");
 await a.waitForSelector('#copyFile');
 await a.evaluate(()=>{
  for(const [name,size] of [['../bad',42],['NUL.bin',3],['huge.bin',2147483649],['negative',-1]]){
   wire(active,'offer',{id:crypto.randomUUID(),name,size})
  }
  wire(active,'askScreen');
 });
 await a.waitForTimeout(300);
 assert.equal(await b.isEnabled('#acceptFile'),false);
 for(const [src,dst,size] of [[a,b,270013],[b,a,0]]){
  await src.waitForSelector('#copyFile',{timeout:4000});
  await dst.evaluate(()=>{window.showSaveFilePicker=async()=>{throw new Error('cancel')}});
  await src.evaluate(()=>document.activeElement.blur());
  const chooser=src.waitForEvent('filechooser',{timeout:4000});
  await src.keyboard.press('Control+c');
  await (await chooser).setFiles({name:'传输.bin',mimeType:'application/octet-stream',buffer:Buffer.alloc(size,123)});
  await dst.waitForSelector('#acceptFile:enabled',{timeout:4000});
  await dst.evaluate(()=>document.activeElement.blur());
  await dst.keyboard.press('Control+v');
  await dst.waitForFunction(()=>document.querySelector('#transferState').textContent.includes('未保存'),null,{timeout:4000});
  await dst.evaluate(()=>{window.total=0;window.showSaveFilePicker=async()=>({createWritable:async()=>({
   write:async buf=>{if(!new Uint8Array(buf).every(x=>x===123))throw Error('bad data');window.total+=buf.byteLength},
   close:async()=>{window.saved=true},abort:async()=>{}
  })})});
  await dst.keyboard.press('Control+v');
  await dst.waitForFunction(()=>window.saved,null,{timeout:7000});
  assert.equal(await dst.evaluate(()=>window.total),size);
  await dst.evaluate(()=>window.saved=false);
 }
 console.log('bidirectional Ctrl+C/V, cancellation and byte checks PASS');
 await b.click('#askScreen');
 await a.waitForFunction(()=>document.querySelector('#transferState').textContent.includes('请求切换'),null,{timeout:4000});
 await a.click('#grant');
 await a.evaluate(()=>window.chrome.webview.dispatchEvent(new MessageEvent("message",{data:"granted"})));
 await b.waitForFunction(()=>document.querySelector('#secure').textContent.includes('键鼠'));
 await b.evaluate(old=>{
  // Queue a stale text event followed by a fresh mouse release above the move coalescing threshold.
  Object.defineProperty(active.dc,'bufferedAmount',{configurable:true,value:140000});
  sendData(active,{type:'input',kind:8,x:98,y:0,epoch:old});
  gesture(2,35425,32543);
  delete active.dc.bufferedAmount;
 },previousGrant);
 await a.waitForFunction(()=>events.includes('input 2 35425 32543'));
 assert.equal(await a.evaluate(()=>events.includes('input 8 98 0')),false);
 await a.evaluate(()=>Object.defineProperty(active.dc,'bufferedAmount',{configurable:true,value:140000}));
 await a.evaluate(()=>window.previous=document.querySelector('video').srcObject);
 await a.click('#changeScreen');
 await a.waitForFunction(()=>previous.getTracks().every(t=>t.readyState==='ended')&&previous!==document.querySelector('video').srcObject,null,{timeout:4000});
 assert.equal(await a.textContent('#secure'),'仅查看');
 await b.waitForFunction(()=>document.querySelector('#secure').textContent.includes('仅查看'));
 await a.evaluate(()=>{delete active.dc.bufferedAmount});
 console.log('stale input rejected, release and revocation under load PASS');
 await a.click('#grant');
 await a.evaluate(()=>window.chrome.webview.dispatchEvent(new MessageEvent("message",{data:"granted"})));
 await b.waitForFunction(()=>document.querySelector('#secure').textContent.includes('键鼠'));
 await b.evaluate(()=>wire(active,'viewOnly'));
 await b.waitForFunction(()=>document.querySelector('#secure').textContent.includes('仅查看'));
 assert.equal(await a.evaluate(()=>active.control),false);
 console.log('source switch and recovery to view-only PASS');
 await b.click('#sound');assert.equal(await b.evaluate(()=>document.querySelector('video').muted),false);
 await b.selectOption('#fps','15');await a.waitForFunction(()=>document.querySelector('#fps').value==='15',null,{timeout:3000});
 await b.click('#full');await b.waitForSelector('#exit',{timeout:3000});await b.click('#exit');
 await a.evaluate(()=>offer(new File([new Uint8Array(50000)],'interrupted.bin')));
 await b.waitForSelector('#acceptFile:enabled');
 await b.evaluate(()=>{
  window.aborted=false;
  window.showSaveFilePicker=async()=>({createWritable:async()=>({
   write:()=>new Promise(resolve=>{window.finishWrite=resolve}),
   close:async()=>{window.saved=true},
   abort:async()=>{window.aborted=true;window.finishWrite()}
  })})
 });
 await b.click('#acceptFile');
 await b.waitForFunction(()=>typeof window.finishWrite==='function',null,{timeout:5000});
 await b.click('#stop');await a.waitForSelector('#setup',{timeout:5000});
 await b.waitForFunction(()=>window.aborted);
 assert.equal(await b.evaluate(()=>window.saved),false);
 await b.evaluate(()=>delete window.finishWrite);
 console.log('disconnect aborts unfinished file PASS');
 assert.equal(await a.evaluate(()=>document.querySelector('video').srcObject===null),true)
 }
 } catch(e){for(const p of [a,b])console.log(await p.textContent('#status'),await p.textContent('#stats'));throw e}
}finally{await browser.close();server.close()}
})().catch(e=>{console.error(e);process.exitCode=1});
