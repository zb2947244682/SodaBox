// npm install --prefix win-cpp/build/icon-tools @resvg/resvg-js@2.6.2
// node win-cpp/icons/build.cjs
const fs = require('node:fs');
const path = require('node:path');
const {Resvg} = require('../build/icon-tools/node_modules/@resvg/resvg-js');
const sizes = [16,20,24,32,40,48,64,96,128,256];
for (const name of ['lite','rapid']) {
    const svg = fs.readFileSync(path.join(__dirname,name+'.svg'));
    const dir = Buffer.alloc(6 + sizes.length * 16);
    dir.writeUInt16LE(1,2);
    dir.writeUInt16LE(sizes.length,4);
    let offset = dir.length;
    const images = sizes.map((size,i) => {
        const bitmap = new Resvg(svg,{fitTo:{mode:'width',value:size}}).render();
        const png = bitmap.asPng();
        fs.writeFileSync(path.join(__dirname,'../build/icon-tools',name+size+'.png'),png);
        let payload = png;
        if (size < 256) {
            const stride = Math.ceil(size/32)*4;
            const mask = 40 + size*size*4;
            payload = Buffer.alloc(mask+stride*size);
            payload.writeUInt32LE(40);
            payload.writeUInt32LE(size,4);
            payload.writeUInt32LE(size*2,8);
            payload.writeUInt16LE(1,12);
            payload.writeUInt16LE(32,14);
            const pixels = bitmap.pixels;
            for(let y=0;y<size;y++) for(let x=0;x<size;x++) {
                const src = ((size-1-y)*size+x)*4, dst=40+(y*size+x)*4;
                const a = pixels[src+3];
                if (!a) payload[mask+y*stride+(x>>3)] |= 128>>(x%8);
                else for(let c=0;c<3;c++) payload[dst+c]=Math.min(255,Math.round(pixels[src+2-c]*255/a));
                payload[dst+3]=a;
            }
        }
        const p = 6+i*16;
        dir[p]=dir[p+1]=size%256;
        dir.writeUInt16LE(1,p+4);
        dir.writeUInt16LE(32,p+6);
        dir.writeUInt32LE(payload.length,p+8);
        dir.writeUInt32LE(offset,p+12);
        offset+=payload.length;
        return payload;
    });
    fs.writeFileSync(path.join(__dirname,'../src',name+'.ico'),Buffer.concat([dir,...images]));
}
