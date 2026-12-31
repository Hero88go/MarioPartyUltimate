// What Mario Party Ultimate takes from Windows elsewhere, for Linux: an https address's answer (the system's own libcurl,
// with its certificates check), SHA-256, the program's path and starting another program. Not used on Windows.
#pragma once
#ifndef _WIN32
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include <dlfcn.h>
#include <spawn.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>
extern char** environ;

namespace mpu_linux {
    // This program's file, as it was started: an update renames the running one, and /proc/self/exe goes with it.
    inline std::filesystem::path find_program() {
#ifdef __ANDROID__
        const char* dir = std::getenv("MPU_PROGRAM_DIR");  // (Game.java: the app's own folder)
        return std::filesystem::path(dir ? dir : ".") / "MarioPartyUltimate";
#endif
        std::error_code ec;
        return std::filesystem::read_symlink("/proc/self/exe", ec);
    }
    inline const std::filesystem::path program = find_program();

    // Another program, started and waited for. Its exit code, or -1 (not started, or stopped after `seconds`).
    inline int run(const std::vector<std::string>& line, int seconds, const std::string& folder = {}) { // (started in the folder)
#ifdef __ANDROID__
        return -1;  // (an app starts no other programs)
#else
        std::vector<char*> args;
        for (const std::string& a : line) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        pid_t pid = 0;
        posix_spawn_file_actions_t todo;
        posix_spawn_file_actions_init(&todo);
        if (!folder.empty()) posix_spawn_file_actions_addchdir_np(&todo, folder.c_str());
        const int started = posix_spawnp(&pid, args[0], &todo, nullptr, args.data(), environ);
        posix_spawn_file_actions_destroy(&todo);
        if (started != 0) return -1;
        for (int i = 0; i < seconds * 20; i++) {
            int status = 0;
            const pid_t got = waitpid(pid, &status, WNOHANG);
            if (got == pid) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            if (got < 0) return -1;
            const timespec t{ 0, 50000000 };
            nanosleep(&t, nullptr);
        }
        kill(pid, SIGKILL);
        waitpid(pid, nullptr, 0);
        return -1;
#endif
    }

    struct Curl {
        void* (*init)() = nullptr;
        int (*set)(void*, int, ...) = nullptr;
        int (*perform)(void*) = nullptr;
        void (*cleanup)(void*) = nullptr;
        int (*info)(void*, int, ...) = nullptr;
        void* (*append)(void*, const char*) = nullptr;
        void (*free_all)(void*) = nullptr;
    };
    inline const Curl* curl() {
        static Curl c;
        static std::once_flag once;
        std::call_once(once, [] {
            void* lib = nullptr;
            for (const char* name : { "libcurl.so.4", "libcurl.so", "libcurl-gnutls.so.4" }) if ((lib = dlopen(name, RTLD_NOW | RTLD_LOCAL))) break;
            if (!lib) { fprintf(stderr, "[web] this system has no libcurl\n"); return; }
            auto start = reinterpret_cast<int (*)(long)>(dlsym(lib, "curl_global_init"));
            c.set = reinterpret_cast<int (*)(void*, int, ...)>(dlsym(lib, "curl_easy_setopt"));
            c.perform = reinterpret_cast<int (*)(void*)>(dlsym(lib, "curl_easy_perform"));
            c.cleanup = reinterpret_cast<void (*)(void*)>(dlsym(lib, "curl_easy_cleanup"));
            c.info = reinterpret_cast<int (*)(void*, int, ...)>(dlsym(lib, "curl_easy_getinfo"));
            c.append = reinterpret_cast<void* (*)(void*, const char*)>(dlsym(lib, "curl_slist_append"));
            c.free_all = reinterpret_cast<void (*)(void*)>(dlsym(lib, "curl_slist_free_all"));
            if (start && c.set && c.perform && c.cleanup && c.info && c.append && c.free_all && start(3) == 0) // (CURL_GLOBAL_DEFAULT)
                c.init = reinterpret_cast<void* (*)()>(dlsym(lib, "curl_easy_init"));
        });
        return c.init ? &c : nullptr;
    }

    // The answer to a GET, or with `body` (JSON) to a POST, piece by piece; `all` its length, 0 if not known. Returns the
    // status, 0 if there was no whole answer or `take` said to stop. HTTPS only; `test`: a server on this PC as well.
    inline long fetch(const std::string& url, const char* who, const std::string* body, bool test, int quiet_seconds,
                      const std::function<bool(const char*, size_t, uint64_t all)>& take) {
        const Curl* c = curl();
        test = test && url.rfind("http://127.0.0.1:", 0) == 0;
        if (!c || (!test && url.rfind("https://", 0) != 0)) return 0;
        void* h = c->init();
        if (!h) return 0;
        struct Call { const Curl* c; void* h; const std::function<bool(const char*, size_t, uint64_t)>& take; } call{ c, h, take };
        size_t (*write)(char*, size_t, size_t, void*) = [](char* p, size_t size, size_t n, void* user) -> size_t {
            Call& call = *static_cast<Call*>(user);
            long code = 0;
            int64_t all = -1;
            call.c->info(call.h, 0x200002, &code);  // CURLINFO_RESPONSE_CODE
            call.c->info(call.h, 0x60000F, &all);   // CURLINFO_CONTENT_LENGTH_DOWNLOAD_T
            if (code != 200) return size * n;
            return call.take(p, size * n, all > 0 ? uint64_t(all) : 0) ? size * n : 0;
        };
        void* headers = c->append(nullptr, body ? "Content-Type: application/json" : "Accept: application/vnd.github+json, application/octet-stream");
        const long protocols = test ? 3 : 2; // (HTTP is 1, HTTPS 2)
        c->set(h, 10002, url.c_str());          // URL
        c->set(h, 181, protocols);              // PROTOCOLS
        c->set(h, 182, protocols);              // REDIR_PROTOCOLS
        c->set(h, 52, body ? 0L : 1L);          // FOLLOWLOCATION
        c->set(h, 68, 5L);                      // MAXREDIRS
        c->set(h, 99, 1L);                      // NOSIGNAL
        c->set(h, 78, 10L);                     // CONNECTTIMEOUT
        c->set(h, 19, 1L);                      // LOW_SPEED_LIMIT ...
        c->set(h, 20, long(quiet_seconds));     // ... for LOW_SPEED_TIME
        c->set(h, 10018, who);                  // USERAGENT
        c->set(h, 10023, headers);              // HTTPHEADER
        c->set(h, 20011, write);                // WRITEFUNCTION
        c->set(h, 10001, &call);                // WRITEDATA
        if (body) {
            c->set(h, 60, long(body->size()));  // POSTFIELDSIZE
            c->set(h, 10015, body->c_str());    // POSTFIELDS
        }
        const int failed = c->perform(h);
        long code = 0;
        c->info(h, 0x200002, &code);
        c->free_all(headers);
        c->cleanup(h);
        if (failed) fprintf(stderr, "[web] no answer (curl %d)\n", failed);
        return failed ? 0 : code;
    }

    struct Sha256 {
        uint32_t s[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
        uint8_t held[64];
        size_t n = 0;
        uint64_t all = 0;
        void block(const uint8_t* p) {
            static const uint32_t k[64] = {
                0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
                0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
                0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
                0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
            auto turn = [](uint32_t x, int by) { return x >> by | x << (32 - by); };
            uint32_t w[64], v[8];
            for (int i = 0; i < 16; i++) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
            for (int i = 16; i < 64; i++)
                w[i] = w[i - 16] + w[i - 7] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
            memcpy(v, s, sizeof v);
            for (int i = 0; i < 64; i++) {
                const uint32_t a = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
                const uint32_t b = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
                for (int j = 7; j > 0; j--) v[j] = v[j - 1];
                v[4] += a;
                v[0] = a + b;
            }
            for (int i = 0; i < 8; i++) s[i] += v[i];
        }
        void add(const char* p, size_t size) {
            all += size;
            while (size > 0) {
                const size_t take = size < 64 - n ? size : 64 - n;
                memcpy(held + n, p, take);
                n += take; p += take; size -= take;
                if (n == 64) { block(held); n = 0; }
            }
        }
        std::string text() {
            const uint64_t bits = all * 8;
            const char one = char(0x80), none = 0;
            add(&one, 1);
            while (n != 56) add(&none, 1);
            char end[8];
            for (int i = 0; i < 8; i++) end[i] = char(bits >> (56 - i * 8));
            add(end, 8);
            std::string t;
            char x[9];
            for (uint32_t v : s) { snprintf(x, sizeof x, "%08x", v); t += x; }
            return t;
        }
    };
}
#endif
