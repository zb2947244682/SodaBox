// Exercise the exact inline scripts embedded in the Windows application.
const assert = require('node:assert/strict');
const vm = require('node:vm');
const page = require('node:fs').readFileSync(process.argv[2], 'utf8');
const article = {querySelector:()=>null};
let render, click, opened, scroll;
const ctx = vm.createContext({
    window: {scrollTo(x, y) { scroll = [x, y]; }},
    document: {
        fonts: {ready: Promise.resolve()},
        body: {classList:{toggle(){}}},
        querySelector: () => article,
        addEventListener: (_, cb) => click = cb,
    },
    chrome: {webview: {
        addEventListener: (_, cb) => render = text => cb({data:'0'+text}),
        postMessage: url => opened = url,
    }},
});
for (const [, script] of page.matchAll(/<script>([\s\S]*?)<\/script>/g)) {
    vm.runInContext(script, ctx);
}
render('# 示例\n\n数学 $E=mc^2$ 和 \\(x+y\\)\n\n$$\n\\frac{1}{2}\n$$\n\n\\[\\sqrt{x}\\]\n\n' +
       '~~~math\n\\sum_{i=1}^n i\n~~~\n\n~~~js\n$x$\n~~~\n\n' +
       '<script>alert(1)</script>\n\n![x](https://example.org/img.png)');
assert.deepEqual(scroll, [0, 0]);
assert.match(article.innerHTML, /<h1>示例/);
assert.equal(article.innerHTML.match(/<math /g).length, 5);
assert.match(article.innerHTML, /<mfrac>/);
assert.match(article.innerHTML, /<msqrt>/);
assert.match(article.innerHTML, /<code class="language-js">\$x\$/);
assert.doesNotMatch(article.innerHTML, /<script|<img/);
assert.equal(article.innerHTML.match(/class="copy-block"/g).length,1);
const link = (ctrlKey, href) => click({target:{closest:s=>s==='a'?{href}:null},ctrlKey,preventDefault(){}});
link(false,'https://example.org/');
link(true,'file:///C:/test.txt');
assert.equal(opened,undefined);
link(true,'https://example.org/');
assert.equal(opened,'https://example.org/');
render('    缩进文本\n\n普通 `行内代码`');
assert.equal(article.innerHTML.match(/class="copy-block"/g).length,1);
let handler, clipboard, reset;
ctx.document.addEventListener=(type,cb)=>{assert.equal(type,'copy');handler=cb};
ctx.document.removeEventListener=()=>{handler=null};
ctx.document.execCommand=cmd=>{
    assert.equal(cmd,'copy');
    handler({preventDefault(){},clipboardData:{setData:(type,text)=>clipboard=[type,text]}});
    return true;
};
ctx.clearTimeout=()=>{};
ctx.setTimeout=fn=>{reset=fn};
const textContent='  中文 <x>\n\t第二行\n';
const button={dataset:{},parentElement:{querySelector:()=>({textContent})},querySelector:()=>({})};
click({target:{closest:()=>button}});
assert.deepEqual(clipboard,['text/plain',textContent]);
assert.equal(handler,null);
assert.equal(button.dataset.result,'ok');
reset();
assert.equal(button.dataset.result,undefined);
ctx.document.execCommand=()=>false;
click({target:{closest:()=>button}});
assert.equal(button.dataset.result,'error');

// The clipboard can contain literal doubled backslashes from serialized Markdown.
for(const slash of ['\\','\\\\']){
    render('示例\n'+slash+'[ y^2=x^3+ax+b '+slash+']\n\n'+
           slash+'[\r\n'+slash+'operatorname{rank} E('+slash+'mathbb Q) ='+
           slash+'operatorname{ord}_{s=1}L(E,s)\r\n'+slash+']\n\n'+
           '行内 '+slash+'('+slash+'frac{1}{2}'+slash+')');
    assert.equal(article.innerHTML.match(/<math /g)?.length,3);
    assert.match(article.innerHTML,/<msup>/);
    assert.match(article.innerHTML,/<msub>/);
    assert.match(article.innerHTML,/<mfrac>/);
    assert.doesNotMatch(article.innerHTML,/katex-error/);
}
render('~~~latex\n\\sqrt{2}\n~~~\n\n`\\\\[x\\\\]`\n\n~~~js\n\\\\[x\\\\]\n~~~');
assert.match(article.innerHTML,/<msqrt>/);
assert.equal(article.innerHTML.match(/<math /g)?.length,1);
