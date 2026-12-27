// Adapter for the standard libretro audio callbacks. One game per :disc process.
#include <jni.h>
#include <dlfcn.h>
#include <pthread.h>
#include "../../../../../win-cpp/arcade/libretro.h"

#define FUNCTIONS(F) \
 F(set_environment) F(set_video_refresh) F(set_audio_sample) F(set_audio_sample_batch) \
 F(set_input_poll) F(set_input_state) F(init) F(deinit) F(api_version) F(get_system_info) \
 F(get_system_av_info) F(set_controller_port_device) F(reset) F(run) F(serialize_size) \
 F(serialize) F(unserialize) F(cheat_reset) F(cheat_set) F(load_game) F(load_game_special) \
 F(unload_game) F(get_region) F(get_memory_data) F(get_memory_size)
#define DECL(name) static __typeof__(&retro_##name) core_##name;
FUNCTIONS(DECL)
static void *core;
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static int16_t samples[16384];
static unsigned used;
static double rate = 48000, phase;
static retro_audio_sample_t local_sample;
static retro_audio_sample_batch_t local_batch;

JNIEXPORT jboolean JNICALL Java_com_jdjy_stream_DiscAudio_open(JNIEnv *env, jobject self, jstring file) {
    if (core) return JNI_FALSE;
    const char *path = (*env)->GetStringUTFChars(env, file, NULL);
    if (!path) return JNI_FALSE;
    core = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    (*env)->ReleaseStringUTFChars(env, file, path);
    if (!core) return JNI_FALSE;
#define LOAD(name) core_##name = dlsym(core, "retro_" #name); if (!core_##name) return JNI_FALSE;
    FUNCTIONS(LOAD)
    return JNI_TRUE;
}

JNIEXPORT jint JNICALL Java_com_jdjy_stream_DiscAudio_read(JNIEnv *env, jobject self, jshortArray dst) {
    pthread_mutex_lock(&guard);
    int n = used;
    if (n > (*env)->GetArrayLength(env, dst)) n = 0;
    if (n) (*env)->SetShortArrayRegion(env, dst, 0, n, samples);
    used = 0;
    pthread_mutex_unlock(&guard);
    return n;
}

static void push(int16_t l,int16_t r) {
    phase += 48000;
    while (phase >= rate) {
        phase -= rate;
        if (used + 2 <= sizeof(samples)/sizeof(*samples)) {
            samples[used++] = l;
            samples[used++] = r;
        }
    }
}
static void sample(int16_t l,int16_t r) {
    pthread_mutex_lock(&guard);
    push(l,r);
    pthread_mutex_unlock(&guard);
    if (local_sample) local_sample(0,0);
}
static size_t batch(const int16_t *data,size_t count) {
    static const int16_t silence[4096] = {0};
    pthread_mutex_lock(&guard);
    for (size_t i=0; data && i<count; ++i) push(data[i*2],data[i*2+1]);
    pthread_mutex_unlock(&guard);
    // Keep the frontend audio clock running without duplicating playback on the phone.
    for (size_t i=0;local_batch && i<count;i+=2048)
        local_batch(silence, count-i>2048 ? 2048 : count-i);
    return count;
}
void retro_set_audio_sample(retro_audio_sample_t cb) { local_sample=cb; core_set_audio_sample(sample); }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { local_batch=cb; core_set_audio_sample_batch(batch); }
void retro_get_system_av_info(struct retro_system_av_info *info) {
    core_get_system_av_info(info);
    pthread_mutex_lock(&guard);
    double hz=info->timing.sample_rate;
    if (hz>=8000 && hz<=384000) rate=hz;
    pthread_mutex_unlock(&guard);
}
#define FWD(ret,name,args,call) ret retro_##name args { return core_##name call; }
FWD(void,set_environment,(retro_environment_t cb),(cb))
FWD(void,set_video_refresh,(retro_video_refresh_t cb),(cb))
FWD(void,set_input_poll,(retro_input_poll_t cb),(cb))
FWD(void,set_input_state,(retro_input_state_t cb),(cb))
FWD(void,init,(void),())
FWD(void,deinit,(void),())
FWD(unsigned,api_version,(void),())
FWD(void,get_system_info,(struct retro_system_info *i),(i))
FWD(void,set_controller_port_device,(unsigned p,unsigned d),(p,d))
FWD(void,reset,(void),())
FWD(void,run,(void),())
FWD(size_t,serialize_size,(void),())
FWD(bool,serialize,(void *d,size_t n),(d,n))
FWD(bool,unserialize,(const void *d,size_t n),(d,n))
FWD(void,cheat_reset,(void),())
FWD(void,cheat_set,(unsigned i,bool e,const char *c),(i,e,c))
FWD(bool,load_game,(const struct retro_game_info *g),(g))
FWD(bool,load_game_special,(unsigned t,const struct retro_game_info *g,size_t n),(t,g,n))
FWD(void,unload_game,(void),())
FWD(unsigned,get_region,(void),())
FWD(void*,get_memory_data,(unsigned id),(id))
FWD(size_t,get_memory_size,(unsigned id),(id))
