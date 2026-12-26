#include <jni.h>
#include <dlfcn.h>

// Play! starts a Java-attached VM worker but libretro loads cores through dlopen,
// without JNI_OnLoad. Initialize its exported Framework API before retro_init.
JNIEXPORT jboolean JNICALL
Java_com_jdjy_arcade_DiscPlayer_preparePlay(JNIEnv *env, jobject player, jstring path) {
    JavaVM *vm = NULL;
    if ((*env)->GetJavaVM(env, &vm) != JNI_OK) return JNI_FALSE;
    // The core stays loaded for the lifetime of the isolated disc process.
    const char *library = (*env)->GetStringUTFChars(env, path, NULL);
    if (!library) return JNI_FALSE;
    void *core = dlopen(library, RTLD_NOW | RTLD_LOCAL);
    (*env)->ReleaseStringUTFChars(env, path, library);
    if (!core) return JNI_FALSE;
    void (*set_vm)(JavaVM *) = (void (*)(JavaVM *))dlsym(core, "_ZN9Framework7CJavaVM9SetJavaVMEP7_JavaVM");
    if (!set_vm) { dlclose(core); return JNI_FALSE; }
    set_vm(vm);
    return JNI_TRUE;
}
