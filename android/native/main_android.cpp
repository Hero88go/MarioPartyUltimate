// Where SDL's activity starts the game (Game.java), and the buttons on the screen: a controller of their own, as SDL sees it.
#include <jni.h>
#include <android/log.h>
#include <pthread.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include "SDL2/SDL.h"

int mpu_main(int argc, char** argv);

// Every thread the game makes has as much stack as on a PC: a driver builds a shader on the caller's, and Android's 1 MB
// is little for the largest.
extern "C" int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
extern "C" int __wrap_pthread_create(pthread_t* t, const pthread_attr_t* given, void* (*run)(void*), void* with) {
    if (given != nullptr) return __real_pthread_create(t, given, run, with);
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 8 << 20);
    const int r = __real_pthread_create(t, &a, run, with);
    pthread_attr_destroy(&a);
    return r;
}

static void* say(void* from) {
    char line[1024];
    FILE* f = fdopen(int(intptr_t(from)), "r");
    const char* keep = getenv("MPU_LOG_FILE");
    FILE* file = keep ? fopen(keep, "w") : nullptr;
    while (fgets(line, sizeof line, f)) {
        __android_log_write(ANDROID_LOG_INFO, "mpu", line);
        if (file) { fputs(line, file); fflush(file); }
    }
    return nullptr;
}

// Tests: MPU_SAMPLE=<thread's name>: where that thread is, every 2 seconds; all: every thread, every 10 seconds after 45.
#include <dirent.h>
#include <dlfcn.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unwind.h>
#include <string>
#include <atomic>
static std::string seen_at;  // where the last thread asked was
static std::atomic<bool> answered;
static void sampled(int, siginfo_t*, void* where) {
    std::string out = "[sample]";
    char one[40];
    auto add = [&](uintptr_t pc) {
        Dl_info i{};
        if (dladdr(reinterpret_cast<void*>(pc), &i) && i.dli_fbase) {
            const char* lib = i.dli_fname ? strrchr(i.dli_fname, '/') : nullptr;  // (its own code without a name)
            snprintf(one, sizeof one, " %.11s+%lx", lib && strcmp(lib, "/libmain.so") != 0 ? lib + 1 : "", (unsigned long)(pc - uintptr_t(i.dli_fbase)));
            out += one;
        }
    };
#if defined(__aarch64__)
    const auto& m = static_cast<ucontext_t*>(where)->uc_mcontext;
    add(m.pc);
    add(m.regs[30]);
    uintptr_t fp = m.regs[29];
    for (int k = 0; k < 14 && fp > 4096 && fp % 8 == 0; k++) { const uintptr_t* f = reinterpret_cast<uintptr_t*>(fp); add(f[1]); if (f[0] <= fp) break; fp = f[0]; }
#endif
    seen_at = out.substr(8);
    out += "\n";
    write(2, out.data(), out.size());
    answered = true;
}
static void* sampler(void* name) {
    struct sigaction a{};
    a.sa_sigaction = sampled;
    a.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGUSR2, &a, nullptr);
    const bool all = strcmp(static_cast<const char*>(name), "all") == 0;
    if (all) sleep(45);
    for (;;) {
        sleep(all ? 10 : 2);
        DIR* d = opendir("/proc/self/task");
        while (dirent* e = d ? readdir(d) : nullptr) {
            char path[64], got[32] = {};
            snprintf(path, sizeof path, "/proc/self/task/%s/comm", e->d_name);
            FILE* f = fopen(path, "r");
            if (!f) continue;
            if (fgets(got, sizeof got, f)) got[strcspn(got, "\n")] = 0;
            fclose(f);
            if (all) { fprintf(stderr, "[thread] %s %s\n", e->d_name, got); usleep(20000); }
            if (atoi(e->d_name) == gettid()) continue;
            if (all || strcmp(got, static_cast<const char*>(name)) == 0) syscall(SYS_tgkill, getpid(), atoi(e->d_name), SIGUSR2);
            if (all) usleep(20000);
        }
        if (d) closedir(d);
    }
}

// Where it crashed, for the first screen's report (Start.java): app/crash.txt, a line for each call.
#include <fcntl.h>
static char crash_file[512];
static struct sigaction before[NSIG];
static void place(int fd, uintptr_t pc) {
    Dl_info i{};
    char line[200];
    const char* name = "?";
    if (dladdr(reinterpret_cast<void*>(pc), &i) && i.dli_fname) { name = strrchr(i.dli_fname, '/'); name = name ? name + 1 : i.dli_fname; }
    const int n = snprintf(line, sizeof line, "%s+%lx %.60s\n", name, (unsigned long)(i.dli_fbase ? pc - uintptr_t(i.dli_fbase) : pc), i.dli_sname ? i.dli_sname : "");
    write(fd, line, size_t(n));
}
static void crashed(int number, siginfo_t* info, void* where) {
    sigaction(number, &before[number], nullptr);  // (the system's own report comes after)
    const int fd = open(crash_file, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        char line[160], name[32] = {};
        pthread_getname_np(pthread_self(), name, sizeof name);
        const int n = snprintf(line, sizeof line, "signal %d code %d at %p in %s\n", number, info->si_code, info->si_addr, name);
        write(fd, line, size_t(n));
#if defined(__aarch64__)
        const auto& m = static_cast<ucontext_t*>(where)->uc_mcontext;
        place(fd, m.pc);
        place(fd, m.regs[30]);
        // Each call keeps the one before's frame and return address; read through a pipe, which says no where memory isn't.
        int ends[2];
        uintptr_t frame = m.regs[29], two[2];
        if (pipe(ends) == 0) for (int k = 0; k < 20 && frame > 4096 && frame % 8 == 0; k++) {
            if (write(ends[1], reinterpret_cast<void*>(frame), sizeof two) != sizeof two || read(ends[0], two, sizeof two) != sizeof two) break;
            place(fd, two[1] & 0x7FFFFFFFFFull);
            if (two[0] <= frame) break;
            frame = two[0];
        }
#endif
        close(fd);
    }
    if (info->si_code <= 0) raise(number);
}
static void watch_for_crashes() {
    const char* dir = getenv("APP_FOLDER_PATH");
    snprintf(crash_file, sizeof crash_file, "%s/crash.txt", dir ? dir : ".");
    struct sigaction a{};
    a.sa_sigaction = crashed;
    a.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int n : { SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGTRAP }) sigaction(n, &a, &before[n]);
}

extern "C" __attribute__((visibility("default"))) int SDL_main(int argc, char** argv) {
    watch_for_crashes();
    int ends[2];
    if (pipe(ends) == 0) {
        setvbuf(stdout, nullptr, _IOLBF, 0);
        setvbuf(stderr, nullptr, _IONBF, 0);
        dup2(ends[1], 1);
        dup2(ends[1], 2);
        pthread_t t;
        pthread_create(&t, nullptr, say, reinterpret_cast<void*>(intptr_t(ends[0])));
        pthread_detach(t);
    }
    if (const char* name = getenv("MPU_SAMPLE")) {
        pthread_t t;
        pthread_create(&t, nullptr, sampler, const_cast<char*>(name));
        pthread_detach(t);
    }
    if (const char* dir = getenv("MPU_PROGRAM_DIR")) if (chdir(dir) != 0) perror("the game's folder");
    const int code = mpu_main(argc, argv);
    fflush(nullptr);
    _exit(code);  // (every start is a new process: nothing of this one is used again)
}

// The app's line until the first picture: pictures shown, shaders being built, shaders built.
namespace plume { extern std::atomic<uint32_t> mpuPicturesShown, mpuPipelinesBuilding, mpuPipelinesBuilt; }
extern "C" JNIEXPORT jintArray JNICALL Java_org_mpu_ultimate_Game_how(JNIEnv* env, jclass) {
    const jint is[] = { jint(plume::mpuPicturesShown), jint(plume::mpuPipelinesBuilding), jint(plume::mpuPipelinesBuilt) };
    jintArray a = env->NewIntArray(3);
    env->SetIntArrayRegion(a, 0, 3, is);
    return a;
}
// Where the threads are when it doesn't come: a line each, for the report.
extern "C" JNIEXPORT jstring JNICALL Java_org_mpu_ultimate_Game_where(JNIEnv* env, jclass) {
    struct sigaction a{};
    a.sa_sigaction = sampled;
    a.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
    sigaction(SIGUSR2, &a, nullptr);
    std::string all;
    DIR* d = opendir("/proc/self/task");
    while (dirent* e = d ? readdir(d) : nullptr) {
        const int id = atoi(e->d_name);
        char path[64], got[32] = {};
        snprintf(path, sizeof path, "/proc/self/task/%s/comm", e->d_name);
        FILE* f = id > 0 && id != gettid() ? fopen(path, "r") : nullptr;
        if (!f) continue;
        if (fgets(got, sizeof got, f)) got[strcspn(got, "\n")] = 0;
        fclose(f);
        static const char* const its[] = { "SDLThread", "RT64", "Gfx", "SP Task", "VI", "mpu", "Thread-" };
        bool ours = false;
        for (const char* i : its) ours |= strncmp(got, i, strlen(i)) == 0;
        if (!ours) continue;
        answered = false;
        if (syscall(SYS_tgkill, getpid(), id, SIGUSR2) != 0) continue;
        for (int k = 0; k < 50 && !answered; k++) usleep(2000);
        if (answered) all += got + seen_at.substr(0, 150) + "\n";
    }
    if (d) closedir(d);
    for (char& c : all) if (c < 0) c = '?';
    return env->NewStringUTF(all.c_str());
}

static std::mutex pad_mutex;
static SDL_Joystick* pad = nullptr;
extern "C" JNIEXPORT void JNICALL Java_org_mpu_ultimate_Pad_set(JNIEnv*, jclass, jint buttons, jint lx, jint ly, jint rx, jint ry, jint lt, jint rt) {
    std::lock_guard lock(pad_mutex);
    if (pad == nullptr) {
        if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) return;
        const int at = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
        if (at < 0) return;
        pad = SDL_JoystickOpen(at);
        if (pad == nullptr) return;
        fprintf(stderr, "[android] the buttons on the screen are a controller\n");
    }
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) SDL_JoystickSetVirtualButton(pad, b, buttons >> b & 1);
    const int axes[] = { lx, ly, rx, ry, lt, rt };
    for (int a = 0; a < 6; a++) SDL_JoystickSetVirtualAxis(pad, a, Sint16(axes[a]));
}
