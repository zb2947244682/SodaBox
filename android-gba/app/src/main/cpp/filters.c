// Display-only ARGB filters. References and licenses are in assets/licenses/filters.txt.
#include <math.h>
#include <stdlib.h>
#include <stdint.h>
#include <pthread.h>
#include <jni.h>

static _Thread_local int W, H;
typedef uint32_t Pixel;
static Pixel palette[32768];
static pthread_once_t paletteOnce = PTHREAD_ONCE_INIT;

static int encode(float linear) {
    return linear <= 0 ? 0 : linear >= 1 ? 255 : (int)(255 * sqrtf(linear) + .5f);
}

// mGBA GBA Color, sRGB matrix. Build once for the 15-bit GBA gamut.
static void makePalette(void) {
    float light[32];
    for (int i = 0; i < 32; ++i) light[i] = .93f * powf(i / 31.f, 2.5f);
    for (int i = 0; i < 32768; ++i) {
        float r = light[i >> 10], g = light[(i >> 5) & 31], b = light[i & 31];
        palette[i] = 0xff000000u | (encode(.80f*r + .275f*g - .075f*b) << 16)
                   | (encode(.135f*r + .64f*g + .225f*b) << 8)
                   | encode(.195f*r + .155f*g + .65f*b);
    }
}

static inline Pixel sample(const Pixel *src, int x, int y) {
    x = x < 0 ? 0 : x >= W ? W - 1 : x;
    y = y < 0 ? 0 : y >= H ? H - 1 : y;
    return src[y * W + x];
}

static inline int lightness(Pixel c) {
    return ((c >> 16) & 255) + ((c >> 8) & 255) + (c & 255);
}

// Evaluate MMPX in mirrored coordinates, with the candidate corner at (-1,-1).
// Each direction is processed in both axes to keep the line rules symmetric.
static inline void mmpx(const Pixel *src, int x, int y, Pixel q[4]) {
    Pixel e = src[y * W + x];
    for (int k = 0; k < 4; ++k) {
        int dx = k & 1 ? 1 : -1, dy = k & 2 ? 1 : -1;
        Pixel d = sample(src, x + dx, y), b = sample(src, x, y + dy);
        if (d == b && d != sample(src,x-dx,y) && b != sample(src,x,y-dy)) {
            Pixel a = sample(src,x+dx,y+dy);
            int darker = lightness(e) < lightness(d);
            if ((!darker || a == e) &&
                (a == e || sample(src,x-dx,y+dy) == e || sample(src,x+dx,y-dy) == e) &&
                (darker || a != d || sample(src,x+2*dx,y) != e || sample(src,x,y+2*dy) != e))
                q[k] = d;
        }
    }
    for (int axis = 0; axis < 2; ++axis) {
        int bit = axis ? 1 : 2, other = 3 ^ bit;
        for (int sign = -1; sign <= 1; sign += 2) {
            int side = sign > 0 ? bit : 0;
            int dx = axis ? sign : 0, dy = axis ? 0 : sign;
            Pixel b = sample(src,x+dx,y+dy), h = sample(src,x-dx,y-dy);
            if (b == e) continue;
            Pixel d = sample(src,x-dy,y-dx), f = sample(src,x+dy,y+dx);
            Pixel a = sample(src,x+dx-dy,y+dy-dx), c = sample(src,x+dx+dy,y+dy+dx);
            Pixel g = sample(src,x-dx-dy,y-dy-dx), i = sample(src,x-dx+dy,y-dy+dx);
            if (a == e && c == e && h == e && sample(src,x-2*dx,y-2*dy) == e &&
                d == b && f == b && sample(src,x+3*dx,y+3*dy) != b)
                q[side] = q[side | other] = b;
            if (lightness(b) < lightness(e) && g == e && i == e && h == e &&
                sample(src,x-2*dx,y-2*dy) == e && a != e && c != e && d != e && f != e)
                q[side] = q[side | other] = b;
        }
    }
    // Extend 2:1 slopes without joining nearby parallel strokes.
    for (int axis = 0; axis < 2; ++axis) for (int k = 0; k < 4; ++k) {
        int dx = k & 1 ? 1 : -1, dy = k & 2 ? 1 : -1;
        int u = axis ? dx : 0, v = axis ? 0 : dy;
        int s = dx-u, t = dy-v;
        Pixel b = sample(src,x+u,y+v);
        if (b != e && b != sample(src,x-u,y-v) && b == sample(src,x+dx,y+dy) &&
            b == sample(src,x-s,y-t) && b == sample(src,x-2*s,y-2*t) &&
            b != sample(src,x+s,y+t) && b != sample(src,x-u+s,y-v+t) &&
            b != sample(src,x-dx,y-dy) && b != sample(src,x-u-2*s,y-v-2*t))
            q[k] = q[k ^ (axis ? 2 : 1)];
    }
}

static void enlarge(const Pixel *src, Pixel *out, int detail) {
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        Pixel e = src[y*W+x], b = sample(src,x,y-1), h = sample(src,x,y+1);
        Pixel d = sample(src,x-1,y), f = sample(src,x+1,y);
        Pixel q[4] = {e,e,e,e};
        if (detail) {
            if (b != e || h != e || d != e || f != e) mmpx(src,x,y,q);
        } else if (b != h && d != f) {
            if (d == b) q[0] = b;
            if (b == f) q[1] = b;
            if (d == h) q[2] = h;
            if (h == f) q[3] = h;
        }
        Pixel *row = out + 4*y*W + 2*x;
        row[0] = q[0]; row[1] = q[1]; row[2*W] = q[2]; row[2*W+1] = q[3];
    }
}

// Preserve diagonal edges in the same nine cells as the desktop Scale3x pass.
static void scale3(const Pixel *src, Pixel *out) {
    for (int y=0; y<H; ++y) for(int x=0; x<W; ++x) {
        Pixel e=src[y*W+x], b=sample(src,x,y-1), h=sample(src,x,y+1);
        Pixel d=sample(src,x-1,y), f=sample(src,x+1,y);
        Pixel q[9]={e,e,e,e,e,e,e,e,e};
        if(b!=h && d!=f) {
            Pixel a=sample(src,x-1,y-1),c=sample(src,x+1,y-1);
            Pixel g=sample(src,x-1,y+1),i=sample(src,x+1,y+1);
            if(d==b)q[0]=d;
            if(b==f)q[2]=f;
            if(d==h)q[6]=d;
            if(h==f)q[8]=f;
            if((d==b && e!=c)||(b==f && e!=a))q[1]=b;
            if((d==b && e!=g)||(d==h && e!=a))q[3]=d;
            if((b==f && e!=i)||(h==f && e!=c))q[5]=f;
            if((d==h && e!=i)||(h==f && e!=g))q[7]=h;
        }
        for (int k=0;k<9;++k)out[(y*3+k/3)*3*W+x*3+k%3]=q[k];
    }
}
static inline int gain(int value, int amount) {
    int scaled = (value * amount + 128) >> 8;
    return scaled > 255 ? 255 : scaled;
}

static inline Pixel mask(Pixel color, int phase, int bright, int dim) {
    int r = gain((color >> 16) & 255, phase == 0 ? bright : dim);
    int g = gain((color >> 8) & 255, phase == 1 ? bright : dim);
    int b = gain(color & 255, phase == 2 ? bright : dim);
    return 0xff000000u | (r << 16) | (g << 8) | b;
}

// Three samples per axis. LCD uses a subtle cell boundary and RGB stripes.
// Lottes-style CRT uses horizontal beam spread, a darker scanline and a staggered mask.
static void display(const Pixel *src, Pixel *out, int crt) {
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        Pixel c = src[y*W+x];
        Pixel *row = out + 9*y*W + x*3;
        for (int k = 0; k < 3; ++k) {
            if (crt) {
                Pixel n = sample(src,x+k-1,y);
                Pixel mix = c - ((c >> 2) & 0x003f3f3f) + ((n >> 2) & 0x003f3f3f);
                row[k] = mask(mix, k, 304, 244);
                row[k+3*W] = mask(mix, (k+1)%3, 330, 276);
                row[k+6*W] = mask(mix, (k+2)%3, 204, 154);
            } else {
                row[k] = row[k+3*W] = mask(c,k,k ? 286 : 249,k ? 249 : 217);
                row[k+6*W] = mask(c,k,k ? 249 : 217,k ? 216 : 188);
            }
        }
    }
}

// Directional 2x interpolation inspired by xBR. Rotate the neighborhood
// around each output corner and compare the two diagonal edge costs.
static inline int distanceRGB(Pixel a, Pixel b) {
    return 2*abs((int)((a>>16)&255)-(int)((b>>16)&255))
         + 3*abs((int)((a>>8)&255)-(int)((b>>8)&255))
         + abs((int)(a&255)-(int)(b&255));
}

static inline Pixel average(Pixel a, Pixel b) {
    return (a & b) + (((a ^ b) & 0xfefefefeu) >> 1);
}

static Pixel corner(const Pixel *src, int x, int y, int dx, int dy) {
    Pixel e = src[y*W+x], f = sample(src,x+dx,y), h = sample(src,x,y+dy);
    if (e == f || e == h) return e;
    Pixel i = sample(src,x+dx,y+dy);
    int across = 4*distanceRGB(f,h) + distanceRGB(e,sample(src,x+dx,y-dy))
        + distanceRGB(e,sample(src,x-dx,y+dy))
        + distanceRGB(i,sample(src,x+2*dx,y)) + distanceRGB(i,sample(src,x,y+2*dy));
    int along = 4*distanceRGB(e,i) + distanceRGB(f,sample(src,x,y-dy))
        + distanceRGB(h,sample(src,x-dx,y))
        + distanceRGB(f,sample(src,x+2*dx,y+dy)) + distanceRGB(h,sample(src,x+dx,y+2*dy));
    if (across >= along) return e;
    Pixel edge = distanceRGB(e,f) < distanceRGB(e,h) ? f : h;
    Pixel mid = average(e,edge);
    return across*2 < along ? mid : average(e,mid);
}

static void interpolate(const Pixel *src, Pixel *out, int sharp) {
    int n = sharp ? 3 : 2;
    for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
        Pixel *row = out + (y*n*W+x)*n;
        for (int v=0; v<n; ++v) for (int u=0; u<n; ++u)
            row[v*n*W+u] = sharp ? src[y*W+x] : corner(src,x,y,2*u-1,2*v-1);
    }
}

JNIEXPORT void JNICALL Java_com_jdjy_feedback_DisplayFilters_applyPixels(
    JNIEnv *env, jobject engine, jint mode, jintArray source, jintArray target,
    jint width, jint height, jint screens) {
    if (width < 1 || height < 1 || width > 8192 || height > 8192 ||
        (screens != 1 && screens != 2) || height % screens || width * height > 8388608) return;
    W = width;
    H = height / screens;
    int scale = mode == 1 || mode == 12 ? 1 : (mode <= 3 || mode == 7 || mode == 10) ? 3 : 2;
    if (mode < 1 || mode == 6 || (mode > 8 && mode!=10 && mode!=12) || (*env)->GetArrayLength(env,source) < W*H*screens ||
        (*env)->GetArrayLength(env,target) < W*H*screens*scale*scale) return;
    if (mode == 1) pthread_once(&paletteOnce, makePalette);
    const Pixel *input = (*env)->GetPrimitiveArrayCritical(env,source,NULL);
    if (!input) return;
    Pixel *output = (*env)->GetPrimitiveArrayCritical(env,target,NULL);
    if (output) {
        for (int index=0; index<screens; ++index) {
        const Pixel *src = input + index*W*H;
        Pixel *out = output + index*W*H*scale*scale;
        if (mode == 1) {
            for (int i = 0; i < W*H; ++i) {
                Pixel c = src[i];
                out[i] = palette[((c >> 9) & 0x7c00) | ((c >> 6) & 0x3e0) | ((c >> 3) & 31)];
            }
        } else if (mode <= 3) display(src,out,mode == 3);
        else if (mode <= 5) enlarge(src,out,mode == 5);
        else if(mode==10) scale3(src,out);
        else if(mode==12) {
            for(int i=0;i<W*H;++i) {
                int r=(src[i]>>16)&255,g=(src[i]>>8)&255,b=src[i]&255;
                out[i]=0xff000000u|((14+(190*r+26*g+8*b)/256)<<16)|
                    ((15+(13*r+189*g+19*b)/256)<<8)|(17+(17*r+36*g+155*b)/256);
            }
        } else interpolate(src,out,mode == 7);
        }
        (*env)->ReleasePrimitiveArrayCritical(env,target,output,0);
    }
    (*env)->ReleasePrimitiveArrayCritical(env,source,(void *)input,JNI_ABORT);
}
