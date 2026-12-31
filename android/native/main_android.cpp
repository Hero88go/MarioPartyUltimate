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
static void sampled(int, siginfo_t*, void* where) {
    std::string out = "[sample]";
    char one[40];
    auto add = [&](uintptr_t pc) {
        Dl_info i{};
        if (dladdr(reinterpret_cast<void*>(pc), &i) && i.dli_fbase) snprintf(one, sizeof one, " %lx", (unsigned long)(pc - uintptr_t(i.dli_fbase))), out += one;
    };
#if defined(__aarch64__)
    const auto& m = static_cast<ucontext_t*>(where)->uc_mcontext;
    add(m.pc);
    add(m.regs[30]);
    uintptr_t fp = m.regs[29];
    for (int k = 0; k < 14 && fp > 4096 && fp % 8 == 0; k++) { const uintptr_t* f = reinterpret_cast<uintptr_t*>(fp); add(f[1]); if (f[0] <= fp) break; fp = f[0]; }
#endif
    out += "\n";
    write(2, out.data(), out.size());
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

extern "C" __attribute__((visibility("default"))) int SDL_main(int argc, char** argv) {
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
