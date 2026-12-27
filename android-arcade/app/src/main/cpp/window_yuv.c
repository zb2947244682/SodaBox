#include <jni.h>
#include <stdint.h>

// MediaCodec flexible YUV420 may expose interleaved or planar chroma with padding.
static uint8_t *plane(JNIEnv *env, jobject buffer, int row, int step, int w, int h) {
    if (row <= 0 || step <= 0) return NULL;
    int64_t last = (int64_t)(h-1)*row + (int64_t)(w-1)*step;
    if (last >= (*env)->GetDirectBufferCapacity(env, buffer)) return NULL;
    return (*env)->GetDirectBufferAddress(env, buffer);
}

JNIEXPORT jboolean JNICALL Java_com_jdjy_rapidgba_Engine_yuv(
    JNIEnv *env, jobject engine, jintArray argb, jint width, jint height,
    jobject yBuf, jint yr, jint ys, jobject uBuf, jint ur, jint us,
    jobject vBuf, jint vr, jint vs) {
    if (width <= 0 || height <= 0 || width > 2048 || height > 2048 ||
        (width | height) & 1 || (*env)->GetArrayLength(env,argb) != width * height)
        return JNI_FALSE;
    uint8_t *y = plane(env,yBuf,yr,ys,width,height);
    uint8_t *u = plane(env,uBuf,ur,us,width/2,height/2);
    uint8_t *v = plane(env,vBuf,vr,vs,width/2,height/2);
    if (!y || !u || !v) return JNI_FALSE;
    const uint32_t *src = (*env)->GetPrimitiveArrayCritical(env,argb,NULL);
    if (!src) return JNI_FALSE;
    for (int j = 0; j < height; j += 2) {
        for (int i = 0; i < width; i += 2) {
            int red = 0, green = 0, blue = 0;
            for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx) {
                uint32_t color = src[(j+dy)*width+i+dx];
                int r = (color>>16)&255, g = (color>>8)&255, b = color&255;
                red += r; green += g; blue += b;
                y[(j+dy)*yr+(i+dx)*ys] = ((66*r+129*g+25*b+128)>>8)+16;
            }
            u[(j/2)*ur+(i/2)*us] = ((-38*red-74*green+112*blue+512)>>10)+128;
            v[(j/2)*vr+(i/2)*vs] = ((112*red-94*green-18*blue+512)>>10)+128;
        }
    }
    (*env)->ReleasePrimitiveArrayCritical(env,argb,(void *)src,JNI_ABORT);
    return JNI_TRUE;
}
