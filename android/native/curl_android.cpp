// The few functions of libcurl the game loads for its web requests, by way of Android's own HTTPS (Web.java).
#include <jni.h>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

static JavaVM* vm = nullptr;
static jclass web = nullptr;
static jmethodID m_open, m_read, m_close;
extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* v, void*) {
    vm = v;
    JNIEnv* env = nullptr;
    vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    web = static_cast<jclass>(env->NewGlobalRef(env->FindClass("org/mpu/ultimate/Web")));
    m_open = env->GetStaticMethodID(web, "open", "(Ljava/lang/String;[B[Ljava/lang/String;III[J)I");
    m_read = env->GetStaticMethodID(web, "read", "(I[B)I");
    m_close = env->GetStaticMethodID(web, "close", "(I)V");
    return JNI_VERSION_1_6;
}
extern "C" JNIEXPORT void JNICALL Java_org_mpu_ultimate_Web_setenv(JNIEnv* env, jclass, jstring name, jstring value) {
    const char* n = env->GetStringUTFChars(name, nullptr);
    const char* v = env->GetStringUTFChars(value, nullptr);
    setenv(n, v, 1);
    env->ReleaseStringUTFChars(value, v);
    env->ReleaseStringUTFChars(name, n);
}
struct Attached {
    JNIEnv* env = nullptr;
    bool mine = false;
    Attached() { if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) { mine = true; vm->AttachCurrentThread(&env, nullptr); } }
    ~Attached() { if (mine) vm->DetachCurrentThread(); }
};
struct List { std::vector<std::string> lines; };
struct Easy {
    std::string url, agent, body;
    bool post = false;
    const char* fields = nullptr;
    long fields_size = -1, connect_ms = 10000, timeout_ms = 0, quiet_s = 30, no_progress = 1, fail_on_error = 0;
    List* headers = nullptr;
    size_t (*write)(char*, size_t, size_t, void*) = nullptr;
    void* write_data = nullptr;
    int (*progress)(void*, int64_t, int64_t, int64_t, int64_t) = nullptr;
    void* progress_data = nullptr;
    long code = 0;
    int64_t length = -1;
};
#define API extern "C" __attribute__((visibility("default")))
API int curl_global_init(long) { return web && m_open && m_read && m_close ? 0 : 2; }
API void* curl_easy_init() { return new Easy; }
API void curl_easy_cleanup(void* h) { delete static_cast<Easy*>(h); }
API void* curl_slist_append(void* l, const char* s) { if (!l) l = new List; static_cast<List*>(l)->lines.push_back(s); return l; }
API void curl_slist_free_all(void* l) { delete static_cast<List*>(l); }
API const char* curl_easy_strerror(int e) { return e == 22 ? "the server refused" : e == 23 ? "stopped" : e == 42 ? "stopped" : "no answer"; }
API int curl_easy_setopt(void* p, int o, ...) {
    Easy& h = *static_cast<Easy*>(p);
    va_list a;
    va_start(a, o);
    switch (o) {
        case 10002: h.url = va_arg(a, const char*); break;
        case 10018: h.agent = va_arg(a, const char*); break;
        case 10023: h.headers = static_cast<List*>(va_arg(a, void*)); break;
        case 10015: h.fields = va_arg(a, const char*); h.post = true; break;
        case 60: h.fields_size = va_arg(a, long); break;
        case 20011: h.write = va_arg(a, size_t (*)(char*, size_t, size_t, void*)); break;
        case 10001: h.write_data = va_arg(a, void*); break;
        case 20219: h.progress = va_arg(a, int (*)(void*, int64_t, int64_t, int64_t, int64_t)); break;
        case 10057: h.progress_data = va_arg(a, void*); break;
        case 43: h.no_progress = va_arg(a, long); break;
        case 45: h.fail_on_error = va_arg(a, long); break;
        case 78: h.connect_ms = va_arg(a, long) * 1000; break;
        case 156: h.connect_ms = va_arg(a, long); break;
        case 155: h.timeout_ms = va_arg(a, long); break;
        case 20: h.quiet_s = va_arg(a, long); break;
        default: break;
    }
    va_end(a);
    return 0;
}
API int curl_easy_getinfo(void* p, int what, ...) {
    Easy& h = *static_cast<Easy*>(p);
    va_list a;
    va_start(a, what);
    if (what == 0x200002) *va_arg(a, long*) = h.code;
    if (what == 0x60000F) *va_arg(a, int64_t*) = h.length;
    va_end(a);
    return 0;
}
API int curl_easy_perform(void* p) {
    Easy& h = *static_cast<Easy*>(p);
    if (h.url.rfind("https://", 0) != 0) return 1;
    static std::atomic<int> next{ 1 };
    const int id = next++;
    std::atomic<bool> done{ false }, stopped{ false };
    // Stops a request waiting for data: asked a few times a second, as libcurl does about once.
    std::thread watch;
    if (h.progress && !h.no_progress) watch = std::thread([&] {
        while (!done) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            if (!done && h.progress(h.progress_data, 0, 0, 0, 0) != 0) {
                stopped = true;
                Attached at;
                at.env->CallStaticVoidMethod(web, m_close, id);
                at.env->ExceptionClear();
                return;
            }
        }
    });
    int result = 0;
    {
        Attached at;
        JNIEnv* env = at.env;
        env->PushLocalFrame(32);
        jbyteArray body = nullptr;
        if (h.post) {
            const std::string b = h.fields_size >= 0 ? std::string(h.fields, size_t(h.fields_size)) : std::string(h.fields);
            body = env->NewByteArray(jsize(b.size()));
            env->SetByteArrayRegion(body, 0, jsize(b.size()), reinterpret_cast<const jbyte*>(b.data()));
        }
        const size_t n = h.headers ? h.headers->lines.size() : 0;
        jobjectArray lines = env->NewObjectArray(jsize(n + 1), env->FindClass("java/lang/String"), nullptr);
        for (size_t i = 0; i < n; i++) env->SetObjectArrayElement(lines, jsize(i), env->NewStringUTF(h.headers->lines[i].c_str()));
        env->SetObjectArrayElement(lines, jsize(n), env->NewStringUTF(("User-Agent: " + h.agent).c_str()));
        jlongArray length = env->NewLongArray(1);
        h.code = env->CallStaticIntMethod(web, m_open, env->NewStringUTF(h.url.c_str()), body, lines, jint(id), jint(h.connect_ms),
                                          jint(h.timeout_ms ? h.timeout_ms : h.quiet_s * 1000), length);
        if (env->ExceptionCheck()) { env->ExceptionClear(); h.code = 0; }
        env->GetLongArrayRegion(length, 0, 1, reinterpret_cast<jlong*>(&h.length));
        if (h.code <= 0) result = stopped ? 42 : 7;
        else if (h.fail_on_error && h.code >= 400) result = 22;
        else {
            jbyteArray buffer = env->NewByteArray(16384);
            std::vector<char> data(16384);
            for (;;) {
                const int got = env->CallStaticIntMethod(web, m_read, jint(id), buffer);
                if (env->ExceptionCheck()) { env->ExceptionClear(); result = 56; break; }
                if (got == -2) { result = 56; break; }
                if (got < 0) break;
                env->GetByteArrayRegion(buffer, 0, got, reinterpret_cast<jbyte*>(data.data()));
                if (got > 0 && h.write && h.write(data.data(), 1, size_t(got), h.write_data) != size_t(got)) { result = 23; break; }
            }
            if (stopped) result = 42;
        }
        env->CallStaticVoidMethod(web, m_close, jint(id));
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
    }
    done = true;
    if (watch.joinable()) watch.join();
    return result;
}
