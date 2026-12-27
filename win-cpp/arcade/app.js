const glyphs = {
  "home": "0001000/0011100/0111110/1111111/0110110/0110110/0110110",
  "find": "0111000/1000100/1000100/1000100/0111000/0000110/0000011",
  "lib": "1111110/1000011/1000011/1111111/1101011/1101011/1111111",
  "net": "0110011/0110011/0000000/1111011/1111101/1111101/0000000",
  "me": "0011100/0011100/0011100/0000000/0111110/1111111/1111111",
  "sun": "1001001/0000000/0011100/1011101/0011100/0000000/1001001",
  "moon": "0011100/0110001/1110000/1111000/1111111/0111110/0011100",
  "play": "0100000/0111000/0111110/0111111/0111110/0111000/0100000",
  "down": "0001000/0001000/0101010/0011100/0001000/1000001/1111111",
  "clock": "0111110/1001001/1001001/1001101/1000001/1000001/0111110",
  "plus": "0000000/0001000/0001000/0111110/0001000/0001000/0000000",
  "star": "0001000/0011100/1111111/0111110/0011100/0110110/0100010",
  "scan": "1100011/1000001/0000000/1111111/0000000/1000001/1100011"
};
const $ = selector => document.querySelector(selector);
const systems = ['GBA','NDS','PSP','PS2','NES','PSX','SFC','PS3'];
const pages = {home:'首页',find:'发现游戏',lib:'游戏库',net:'联机中心',core:'核心管理',me:'我的'};
const art = i => 'game'+i+'.webp';
const esc = s => String(s).replaceAll('&','&amp;').replaceAll('<','&lt;').replaceAll('>','&gt;').replaceAll('"','&quot;');
const send = (...args) => window.chrome.webview.postMessage(args.join('\t'));
const get = (key,def) => JSON.parse(localStorage.getItem(key)??'null')??def;
const set = (key,value) => localStorage.setItem(key,JSON.stringify(value));
const pick = list => list[Math.floor(Math.random()*list.length)];
const nickname = () => pick('勇敢 机灵 快乐 温柔 调皮 聪明 热血 悠闲 冷静 神秘 幸运 元气 迷糊 超级 无敌 闪耀 甜蜜 清爽 自由 热心 安静 活泼 轻快 飞天 冒险 复古 梦幻 奇妙 可爱 热情 认真 率真 酷酷 蓝色 橙色 绿色 金色 粉色 星空 阳光 坚强 敏捷 迅捷 无畏 俏皮 天才 善良 幽默 可靠 开心'.split(' '))+pick('勇者 骑士 法师 侦探 猫咪 小熊 猎人 飞鸟 小龙 狐狸 海豚 水手 企鹅 熊猫 松鼠 兔子 精灵 汽水 狼崽 玩家'.split(' '));
const user=get('profile',{id:crypto.randomUUID().slice(0,8).toUpperCase(),name:nickname(),avatar:0});
set('profile',user);
let source='';
let games=[],local=[],cores={},root='',version='',page='home',filter='',query='',single=get('single',false),
    liked=get('liked',[]),favorites=get('favorites',[]),mode='',hero=0,historyStack=[],detail=null,platform=get('platform','GBA'),timer;
function icon(key){
    const rows=({core:'1111111/1000001/1011101/1010101/1011101/1000001/1111111',
        grid:'1110111/1110111/1110111/0000000/1110111/1110111/1110111',
        list:'1011111/0000000/1011111/0000000/1011111/0000000/1011111',...glyphs})[key];
    if(!rows)return '';
    let d='';
    rows.split('/').forEach((r,y)=>[...r].forEach((c,x)=>{if(c==='1')d+='M'+x+' '+y+'h1v1h-1z'}));
    return '<svg aria-hidden="true" viewBox="0 0 7 7"><path d="'+d+'"/></svg>';
}
function consoleIcon(id){
    const color=['#ad93ff','#63cde4','#8399b0','#8cafff','#ff9289','#e6e6d5','#c8b4ed','#ffce56'][systems.indexOf(id)]||'#6ce6b5';
    let shape='<path fill="'+color+'" d="M1 4h22v10H1z"/><path d="M3 8h4m-2-2v4m13-1h1m1-2h1"/>';
    if(['GBA','PSP'].includes(id)) shape+='<path fill="#18393a" d="M8 5h8v7H8z"/><path stroke="#b7f4df" d="M9 6h5"/>';
    if(id==='NDS')shape+='<path fill="'+color+'" d="M4 1h16v7H4zM4 8h16v7H4z"/><path fill="#18393a" d="M8 2h8v5H8zm0 7h8v5H8z"/>';
    if(['PSX','SFC','PS3','PS2','NES'].includes(id))shape+='<path d="M9 8h5m-5 2h5"/><path fill="#ff7060" d="M17 9h2v2h-2zm3-3h2v2h-2z"/>';
    if(!id)shape='<path fill="none" d="M4 2h9v9H4zM13 11h2v2h2v2h2" stroke-width="2"/>';
    return '<svg viewBox="0 0 24 16" fill="none" stroke="#18393a" shape-rendering="crispEdges">'+shape+'</svg>';
}
const button=(cmd,text,cls='',title='')=>'<button data-do="'+esc(cmd)+'" class="'+cls+'" title="'+esc(title)+'">'+text+'</button>';
const row=html=>'<div class="row">'+html+'</div>';
const bar=html=>'<div class="bar">'+html+'</div>';
const panel=html=>'<div class="panel stack">'+html+'</div>';
const toast=msg=>{clearTimeout(timer);$('output').textContent=msg;$('output').hidden=false;timer=setTimeout(()=>$('output').hidden=true,3100)};
const theme=()=>{document.documentElement.classList.toggle('dark',get('dark',false));document.documentElement.dataset.skin=get('skin','mint');send('skin',get('skin','mint'),get('dark',false)?'dark':'light')};
const toggle=()=>button('layout',icon(single?'grid':'list'),'',single?'切换为网格':'切换为单列');
const select=(name,items,selected)=>'<select id="'+name+'">'+items.map(id=>'<option value="'+id+'" '+(id===selected?'selected':'')+'>'+(id||'全部平台')+'</option>').join('')+'</select>';
const titleOf=path=>path.split('\\').pop().replace(/\.[^.]+$/,'');
function cover(id,n){
    return '<div class="art"><img loading="lazy" src="'+art(n)+'"><span class="tag '+id+'">'+id+'</span></div>';
}
const genres=['经营 生活','角色扮演 冒险','体育 竞速','策略 战棋','动作 格斗','平台 休闲','音乐 解谜 推理','射击 潜行 生存'];
const tag=g=>'<span class="tag t'+genres.findIndex(types=>types.split(' ').includes(g.genre))+'">'+esc(g.genre)+'</span>';
const normalize=s=>s.toLowerCase().replace(/口袋妖怪|宠物小精灵|精灵宝可梦|pok[eé]mon/g,'宝可梦').replace(/[\s·_：:—-]/g,'');
function match(file){
    const name=normalize(file.title);
    return games.filter(g=>g.system===file.system).sort((a,b)=>b.title.length-a.title.length).find(g=>{
        const key=normalize(g.title);
        return name.includes(key)||key.includes(name)&&name.length>=4||
            (name.includes('宝可梦')&&key.startsWith('宝可梦')&&name.includes(key.slice(3)))||
            (name.includes('矿石镇')&&key.includes('矿石镇'));
    });
}
const cardArt=g=>g.path?match(g)?.art??(systems.indexOf(g.system)*10+[...g.title].reduce((v,c)=>v+c.charCodeAt(0),0)%10):g.art;
const sourceTag=g=>g.downloaded?'<span class="tag GBA">已下载</span>':'<span class="tag">本地导入</span>';
function card(g,compact=false){
    const file=!!g.path;
    const n=cardArt(g);
    const stats=file?sourceTag(g)+icon(favorites.includes(g.path)?'star':'play'):
        tag(g)+'<span class="score">'+icon('star')+g.score+'</span>';
    const body=cover(g.system,n)+'<div class="info"><strong>'+esc(g.title)+'</strong>'+
        (single&&!compact?'<p>'+esc(file?g.path:g.story)+'</p>':'')+bar(stats)+'</div>';
    return button((file?'file:':'game:')+(file?local.indexOf(g):g.id),body,'card',g.title);
}
const grid=(items,compact=false)=>items.length?'<div class="grid '+(single&&!compact?'list':'')+'">'+items.map(g=>card(g,compact)).join('')+'</div>':panel('<h3>没有找到游戏</h3><p>试试其他关键词或平台。</p>');
function featured(){
    const g=games[hero%Math.min(games.length,5)];
    return button('game:'+g.id,'<img src="'+art(g.art)+'"><span class="dots">'+(hero+1)+' / '+Math.min(5,games.length)+'</span><div class="caption"><span>'+g.system+'　/　'+esc(g.genre)+'</span><strong>'+esc(g.title)+'</strong></div>','hero');
}
function home(){
    const last=local.find(f=>f.path===get('last',''));
    return '<div class="showcase"><div id="feature">'+featured()+'</div><div class="portals">'+
        bar('<h3>选择平台</h3>'+button('nav:core',icon('core')+'核心管理'))+
        '<div class="platforms">'+[...systems.slice(0,7),''].map(id=>button('discover:'+id,consoleIcon(id)+(id||'更多'))).join('')+'</div>'+
        row(button(last?'play:'+local.indexOf(last):'nav:lib',icon(last?'play':'lib')+(last?'继续游戏':'我的游戏库'),'on',last?.title||'')+button('nav:net',icon('net')+'联机中心','gold'))+
        '</div></div>'+bar('<h3>精选推荐</h3>'+row(button('discover:','全部游戏 ›')+toggle()))+grid(games.slice(0,12));
}
function browse(){
    const library=page==='lib';
    const items=(library?local:games).filter(g=>(!filter||filter===g.system)&&(!library||!source||g.downloaded===(source==='已下载'))&&
        (!mode||(library?favorites.includes(g.path):liked.includes(g.id)))&&
        normalize(g.title+g.system+(g.genre||'')).includes(normalize(query)));
    return '<div class="tools"><input class="grow" id="query" placeholder="搜索游戏名称或类型" value="'+esc(query)+'">'+
        select('filter',['',...systems],filter)+button('liked',icon('star')+(library?'收藏':'点赞'),mode?'on':'')+
        button(library?'sync':'refresh',library?'重新扫描':'刷新')+toggle()+'</div>'+
        (library?row(select('platform',systems,platform)+button('import',icon('plus')+'导入文件','on')+button('scan',icon('scan')+'扫描目录')+button('root','打开目录')+button('transfer','游戏传输')):'')+
        bar('<h3>'+(library?'我的游戏':'精选推荐')+' · '+items.length+'</h3>'+(library?row(['','已下载','本地导入'].map(v=>button('source:'+v,v||'全部',source===v?'on':'')).join('')):filter?button('library:'+filter,filter+' 游戏库','gold'):''))+
        (library&&!local.length?panel('<h2>装入你的第一张卡带</h2><p>选择平台后导入文件，或将游戏放入根目录下对应的平台文件夹。原有文件和存档会留在原处。</p>'+'<p>'+esc(root)+'</p>'):grid(items));
}
function details(g){
    const file=!!g.path,stored=file?g:local.find(f=>match(f)?.id===g.id),meta=file?match(g):g;
    const active=file?favorites.includes(g.path):liked.includes(g.id);
    const related=games.filter(x=>x.id!==meta?.id);
    const rank=x=>(x.genre===meta?.genre?4:0)+(x.system===g.system?2:0)+(liked.includes(x.id)?1:0);
    const similar=related.sort((a,b)=>rank(b)-rank(a)).slice(0,4);
    const hot=related.filter(x=>!similar.includes(x)).sort((a,b)=>b.downloads-a.downloads).slice(0,4);
    return '<div class="detail">'+cover(g.system,cardArt(g))+'<div class="stack">'+
        row('<span class="tag '+g.system+'">'+g.system+'</span>'+(meta?tag(meta):'')+(file?sourceTag(g):''))+
        '<h2>'+esc(g.title)+'</h2>'+(meta?row(icon('star')+meta.score+' 分　'+icon('down')+meta.downloads+' 下载　'+(meta.likes+Number(liked.includes(meta.id)))+' 赞')+'<p>'+esc(meta.story)+'</p>':'')+
        row(button('like',icon('star')+(active?'已':'')+(file?'收藏':'点赞'),active?'gold':'')+button('nav:core','核心管理'))+'</div></div>'+
        (stored?panel('<h3>本地文件</h3><p>'+esc(stored.path)+'</p>'+(file?row(button('remove','移出游戏库')+button('deleteRom','删除 ROM')):'')):'')+
        (meta?panel('<h3>小编点评</h3><p>'+esc(meta.review)+'</p>'):'')+
        '<h3>猜你喜欢</h3>'+grid(similar,true)+'<h3>热门游戏</h3>'+grid(hot,true)+
        '<div class="panel bar buy"><strong>'+g.system+' · '+(builtIn(g.system)?'内置 '+engines[g.system]:cores[g.system]?esc(cores[g.system].slice(0,8)):'未安装核心')+'</strong>'+
        (stored?button('play:'+local.indexOf(stored),icon('play')+(builtIn(g.system)||cores[g.system]?'开始游戏':'安装核心并游玩'),'on'):row(button('library:'+g.system,'导入本地游戏')+'<button disabled>下载 · 敬请期待</button>'))+'</div>';
}
const engines={GBA:'mGBA',NDS:'melonDS',PSP:'PPSSPP',PS2:'Play!',NES:'FCEUmm',PSX:'PCSX ReARMed',SFC:'bsnes',PS3:'RPCS3 · 实验性'};
const builtIn=id=>id!=='PS3';
function corePage(){
    return panel('<h3>7 个内置 · 1 个可选</h3><p>仅 PS3 需要单独安装。首次启动可自动下载，也可导入 .sodacore 离线包。更新或卸载不会删除游戏和存档。</p><p>游戏键 WASD / J K U I / Q E，开始 Enter，选择 Space。P 暂停，F11 沉浸，Shift+F6 快存，F6 快读。PS3 为实验性支持，需自备系统固件。</p>')+
        systems.map(id=>panel(bar(consoleIcon(id)+'<strong>'+id+'</strong><div class="grow">'+engines[id]+
        '<p>'+(builtIn(id)?'内置 · 随主程序更新':cores[id]?'已安装 · '+esc(cores[id].slice(0,8)):'未安装')+'</p></div>'+
        (id==='GBA'?button('player:GBA','启动','on'):builtIn(id)?button('library:'+id,'游戏库'):row(
            button('install:'+id,cores[id]?'更新':'安装','on')+button('core:'+id,'离线导入')+
            (cores[id]?button('uninstall:'+id,'卸载'):'')))))).join('');
}
const avatar=i=>'<img src="avatar'+i+'.webp" alt="头像 '+(i+1)+'">';
function profile(){
    return panel(row(avatar(user.avatar)+'<div class="grow"><h2>'+esc(user.name)+'</h2><p>玩家 ID　'+user.id+'</p></div>'+button('edit','编辑资料','on')))+
    panel('<h3>GBA 工具</h3>'+row(button('controls','按键映射')+button('link','链接下载')+button('share','发送游戏')+button('player:GBA','打开播放器')))+
    panel('<h3>界面皮肤</h3>'+row(['薄荷牧场','莓果汽水','海盐蓝'].map((label,i)=>{
        const key=['mint','berry','ocean'][i];
        return button('skin:'+key,label,get('skin','mint')===key?'on':'');
    }).join('')+button('theme',get('dark',false)?'日间模式':'夜间模式')))+
    panel('<h3>游戏根目录</h3><p>'+esc(root||'尚未设置')+'</p>'+row(button('root','打开目录')+button('sync','重新扫描')))+
    panel(bar('<h3>我的点赞 · '+liked.length+'</h3>'+button('myLikes','查看全部 ›')))+
    panel(bar('<h3>我的收藏 · '+favorites.length+'</h3>'+button('myFav','查看全部 ›')));
}
function render(){
    $('nav').innerHTML=Object.entries(pages).map(([id,text])=>button('nav:'+id,icon(id)+text,id===page?'on':'',text)).join('');
    $('footer').innerHTML=button('nav:me',avatar(user.avatar)+esc(user.name),'','我的资料')+'<small>汽水游戏厅　v'+esc(version)+'</small>';
    $('header').innerHTML=(detail?button('back','‹ 返回'):'')+'<h2>'+(detail?'游戏详情':page==='home'?'首页':pages[page])+'</h2>'+
        (!detail&&['lib','find'].includes(page)?'':button('search',icon('find')+'搜索游戏','search'))+button('theme',icon(get('dark',false)?'sun':'moon'),'','日夜模式');
    $('section').innerHTML=detail?details(detail):page==='home'?home():page==='lib'||page==='find'?browse():page==='core'?corePage():page==='me'?profile():
        panel('<h2>GBA 联机与直播</h2><p>选择游戏后，可以创建房间、加入好友的对局，或观看正在进行的直播。联机前请先保存当前单机游戏。</p>'+
            row(button('lobby',icon('net')+'进入联机大厅','on')+button('library:GBA','GBA 游戏库')));
}
function go(id,system='',likes=false){
    source='';page=id;detail=null;historyStack=[];query='';filter=system;mode=likes;
    if(system)platform=system;
    render();scrollTo(0,0);
}
function back(){
    if(!detail)return;
    const prev=historyStack.pop();
    detail=prev?.detail??null;render();scrollTo(0,prev?.y??0);
}
function modal(html){
    const dialog=$('dialog');
    dialog.innerHTML='<div class="stack">'+html+'</div>';
    dialog.showModal();
}
function action(cmd){
    const [op,arg]=cmd.split(':');
    switch(op){
    case 'nav':return go(arg);
    case 'discover':return go('find',arg);
    case 'library':return go('lib',arg);
    case 'myLikes':return go('find','',true);
    case 'myFav':return go('lib','',true);
    case 'search':go('find');$('#query').focus();return;
    case 'layout':set('single',single=!single);break;
    case 'theme':set('dark',!get('dark',false));theme();break;
    case 'skin':set('skin',arg);theme();break;
    case 'source':source=arg;break;
    case 'liked':mode=!mode;break;
    case 'back':return back();
    case 'file':case 'game':
        historyStack.push({detail,y:scrollY});
        detail=op==='file'?local[+arg]:games.find(g=>g.id===arg);scrollTo(0,0);break;
    case 'like':{
        const file=!!detail.path,items=file?favorites:liked,key=detail.path||detail.id;
        if(items.includes(key))items.splice(items.indexOf(key),1);else items.push(key);
        set(file?'favorites':'liked',items);break;
    }
    case 'deleteRom':return send('deleteRom',detail.system,detail.path);
    case 'remove':
        return modal('<h3>移出游戏库？</h3><p>源文件和存档会保留。</p>'+row(button('cancel','取消')+button('confirmRemove','移出','gold')));
    case 'confirmRemove':
        $('dialog').close();send('remove',detail.system,detail.path);
        favorites=favorites.filter(p=>p!==detail.path);set('favorites',favorites);return go('lib');
    case 'play':{
        const game=local[+arg];
        return send('play',game.system,game.path);
    }
    case 'player':return send('play',arg);
    case 'uninstall':return modal('<h3>卸载 '+arg+' 核心？</h3><p>游戏和存档会保留。</p>'+row(button('cancel','取消')+button('reset:'+arg,'卸载','gold')));
    case 'reset':$('dialog').close();return send(op,arg);
    case 'install':case 'core':return send(op,arg);
    case 'import':case 'scan':case 'sync':
        if(op!=='sync'){filter=platform;query='';mode=false;source='';}
        return send(op,platform);
    case 'refresh':toast('正在更新游戏目录…');return send(op);
    case 'root':return send(op);
    case 'lobby':case 'controls':case 'transfer':case 'share':case 'link':return send(op);
    case 'edit':
        return modal('<h3>编辑资料</h3>'+row('<input id="name" maxlength="6" class="grow" value="'+esc(user.name)+'">'+button('random','随机'))+
            '<div class="avatars">'+Array.from({length:16},(_,i)=>button('avatar:'+i,avatar(i),user.avatar===i?'on':'')).join('')+'</div>'+row(button('cancel','取消')+button('save','保存','on')));
    case 'avatar':
        document.querySelectorAll('.avatars button').forEach((b,i)=>b.classList.toggle('on',i===+arg));return;
    case 'random':$('#name').value=nickname();return;
    case 'cancel':$('dialog').close();return;
    case 'save':
        user.name=$('#name').value.trim()||user.name;
        user.avatar=Number($('.avatars .on').dataset.do.split(':')[1]);set('profile',user);$('dialog').close();break;
    default:return;
    }
    render();
}
document.addEventListener('click',e=>{
    const button=e.target.closest('[data-do]');
    if(button)action(button.dataset.do);
});
document.addEventListener('change',e=>{
    const {id,value}=e.target;
    if(id==='filter'){filter=value;if(filter)platform=filter;}
    else if(id==='platform'){platform=value;filter=value;set('platform',platform);}
    else return;
    render();
});
function search(e){
    if(e.target.id!=='query'||e.isComposing)return;
    query=e.target.value;
    const pos=e.target.selectionStart;
    render();$('#query').focus();$('#query').setSelectionRange(pos,pos);
}
document.addEventListener('input',search);
document.addEventListener('compositionend',search);
document.addEventListener('keydown',e=>{
    if($('dialog').open)return;
    if(e.key==='Escape')back();
    if(e.ctrlKey&&e.key==='f'){e.preventDefault();action('search');}
});
function catalog(data){
    const ids=new Set();
    if(!Array.isArray(data)||!data.length||data.length>1000)throw Error();
    return data.map(g=>{
        const system=g.platform.toUpperCase();
        if(!systems.includes(system)||!/^[-a-z0-9_]+$/i.test(g.id)||ids.has(g.id)||
           ![g.title,g.story,g.genre,g.review,g.id].every(v=>typeof v==='string'&&v.length>0&&v.length<=240)||
           ![g.art,g.score,g.likes,g.downloads].every(v=>Number.isSafeInteger(v)&&v>=0)||g.art>79)throw Error();
        ids.add(g.id);
        return {system,id:g.id,art:g.art,title:g.title,story:g.story,review:g.review,genre:g.genre,score:g.score,downloads:g.downloads,likes:g.likes};
    }).sort((a,b)=>b.score-a.score);
}
window.chrome.webview.addEventListener('message',({data})=>{
    const [op,...parts]=data.split('\t');
    if(op==='progress'){
        clearTimeout(timer);progress=parts[0];$('output').hidden=!progress;
        $('output').textContent=progress+' · 正在安装核心 '+parts[1]+'%';return;
    }
    if(op==='error')return toast(parts[0]);
    if(op==='deleted'){
        favorites=favorites.filter(p=>p!==parts[0]);set('favorites',favorites);
        if(get('last','')===parts[0])set('last','');
        go('lib');toast('已删除 ROM，存档已保留');return;
    }
    if(op==='played'){set('last',parts[0]);render();return;}
    if(op==='catalog'){
        try {games=catalog(JSON.parse(data.slice(8)));hero=0;render();toast('游戏目录已更新');}
        catch{toast('目录数据无效，继续使用本地目录');}
        return;
    }
    if(op!=='state')return;
    const [line,...files]=data.split('\n');
    [,root,version]=line.split('\t');
    $('#intro span').textContent='Windows　v'+version;
    cores={};local=[];
    for(const file of files){
        const [system,path,downloaded]=file.split('\t');
        if(system.startsWith('+'))cores[system.slice(1)]=path;
        else local.push({system,path,downloaded:!!downloaded,title:titleOf(path)});
    }
    if(detail?.path) detail=local.find(f=>f.path===detail.path);
    historyStack.forEach(s=>{if(s.detail?.path)s.detail=local.find(f=>f.path===s.detail.path)});
    render();
});
theme();
fetch('catalog.json').then(r=>r.json()).then(data=>{
    games=catalog(data);send('init');
    setInterval(()=>{
        if(page==='home'&&!detail&&!document.hidden&&$('#feature')&&!$('#feature').matches(':hover,:focus-within')){
            hero=(hero+1)%Math.min(games.length,5);$('#feature').innerHTML=featured();
        }
    },6000);
}).catch(()=>toast('无法读取游戏目录'));
