/* Platform abstraction. The default host build uses the C library and POSIX
 * calls. The fakecc build (FAKEJS_FAKECC=1, set by tools/prep_fakecc.py) has
 * no libc: it talks to the kernel through the raw __syscall helper of the
 * fakecc runtime, with the same Linux x86-64 numbering fakecc's own runtime
 * uses. A future fakeos port keeps this file and replaces the bodies.
 *
 * fakeos enables NX and rejects writable+executable anonymous mappings, so
 * executable pages are mapped writable, written, and then made executable
 * (fjs_pal_protect_exec). The RWX shortcut is only tried when mprotect is
 * unavailable, and the JIT stays disabled when the kernel refuses it.
 */
#include "fakejs_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>

#if FAKEJS_FAKECC

extern long __syscall(long n, ...);
extern long __fakecc_map_private_anon;
extern long __fakecc_map_fixed_anon;

#define SYS_READ 0
#define SYS_WRITE 1
#define SYS_OPEN 2
#define SYS_CLOSE 3
#define SYS_MMAP 9
#define SYS_MPROTECT 10
#define SYS_MUNMAP 11
#define SYS_GETTIMEOFDAY 96
#define SYS_FORK 57
#define SYS_EXECVE 59
#define SYS_WAIT4 61
#define SYS_CLOCK_GETTIME 228
#define SYS_EXIT 60

static void *sys_mmap(unsigned long addr, unsigned long len, long prot, long flags) {
    long p = __syscall(SYS_MMAP, (long)addr, (long)len, prot, flags, -1L, 0L);
    if (p < 0 && p > -4096L) {
        return 0;
    }
    return (void *)(long)p;
}

static long long sys_time_ms(void) {
    /* struct timeval { long tv_sec; long tv_usec; } */
    long tv[2];
    tv[0] = 0;
    tv[1] = 0;
    if (__syscall(SYS_GETTIMEOFDAY, (long)tv, 0L) == 0) {
        return (long long)tv[0] * 1000LL + (long long)tv[1] / 1000LL;
    }
    return 0;
}

#else /* !FAKEJS_FAKECC: real libc */

#if defined(__APPLE__)
#define _DARWIN_C_SOURCE 1
#else
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#endif
#include <sys/mman.h>
#include <sys/time.h>
#include <time.h>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#if defined(__APPLE__) && defined(__aarch64__)
extern "C" void sys_icache_invalidate(void *start, size_t length);
#endif

#endif /* FAKEJS_FAKECC */

void *fjs_pal_alloc(unsigned long size) {
    if (size == 0) {
        return 0;
    }
    return malloc(size);
}

void fjs_pal_free(void *ptr) {
    free(ptr);
}

void *fjs_pal_realloc(void *ptr, unsigned long size) {
    if (size == 0) {
        free(ptr);
        return 0;
    }
    return realloc(ptr, size);
}

void fjs_pal_log(const char *message) {
    if (message != 0) {
        fprintf(stderr, "%s\n", message);
    }
}

void fjs_pal_abort(const char *message) {
    fprintf(stderr, "fakejs: fatal: %s\n", message ? message : "abort");
    fflush(stderr);
    abort();
}

long fjs_pal_monotonic_ns(void) {
#if FAKEJS_FAKECC
    /* struct timespec { long tv_sec; long tv_nsec; }, CLOCK_MONOTONIC = 1 */
    long ts[2];
    ts[0] = 0;
    ts[1] = 0;
    if (__syscall(SYS_CLOCK_GETTIME, 1L, (long)ts) == 0) {
        return (long)ts[0] * 1000000000L + (long)ts[1];
    }
    return sys_time_ms() * 1000000L;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (long)ts.tv_sec * 1000000000L + (long)ts.tv_nsec;
    }
    return fjs_pal_wall_time_ms() * 1000000L;
#endif
}

long long fjs_pal_wall_time_ms(void) {
#if FAKEJS_FAKECC
    return sys_time_ms();
#else
    struct timeval tv;
    if (gettimeofday(&tv, 0) == 0) {
        return (long long)tv.tv_sec * 1000LL + (long long)tv.tv_usec / 1000LL;
    }
    return 0;
#endif
}

/* Local timezone offset (minutes east of UTC) for the given instant. The
 * fakecc runtime has no timezone database, so it reports UTC. */
int fjs_pal_local_offset(long long utc_ms) {
#if FAKEJS_FAKECC
    (void)utc_ms;
    return 0;
#else
    time_t t = (time_t)(utc_ms / 1000);
    struct tm utc;
    time_t candidates[2];
    int i;
    if (utc_ms < -8640000000000000LL || utc_ms > 8640000000000000LL) {
        return 0;
    }
    memset(&utc, 0, sizeof utc);
    if (gmtime_r(&t, &utc) == 0) {
        return 0;
    }
    /* Interpret the UTC wall clock as local time; mktime then yields
     * t - offset. Try both DST flags and keep the one that round-trips. */
    utc.tm_isdst = 0;
    candidates[0] = mktime(&utc);
    utc.tm_isdst = 1;
    candidates[1] = mktime(&utc);
    for (i = 0; i < 2; i++) {
        time_t local_t = candidates[i];
        long long offset_secs = (long long)t - (long long)local_t;
        time_t probe = (time_t)((long long)t + offset_secs);
        struct tm check;
        memset(&check, 0, sizeof check);
        if (localtime_r(&probe, &check) == 0) {
            continue;
        }
        if (check.tm_year == utc.tm_year && check.tm_mon == utc.tm_mon && check.tm_mday == utc.tm_mday
            && check.tm_hour == utc.tm_hour && check.tm_min == utc.tm_min && check.tm_sec == utc.tm_sec) {
            return (int)(offset_secs / 60);
        }
    }
    return 0;
#endif
}

#if FAKEJS_FAKECC
static int g_exec_mode = -1;   /* -1 unknown, 0 unsupported, 1 rw+mprotect, 2 rwx */

static void probe_exec(void) {
    void *p;
    long r;
    if (g_exec_mode >= 0) {
        return;
    }
    g_exec_mode = 0;
    p = sys_mmap(0, 4096, 3, __fakecc_map_private_anon);
    if (p == 0) {
        return;
    }
    r = __syscall(SYS_MPROTECT, (long)p, 4096L, 5L);
    if (r == 0) {
        g_exec_mode = 1;
    } else {
        g_exec_mode = 0;
    }
    __syscall(SYS_MUNMAP, (long)p, 4096L);
    if (g_exec_mode == 0) {
        /* Some kernels allow RWX anonymous mappings directly. */
        p = sys_mmap(0, 4096, 7, __fakecc_map_private_anon);
        if (p != 0) {
            g_exec_mode = 2;
            __syscall(SYS_MUNMAP, (long)p, 4096L);
        }
    }
}
#else
static int g_exec_mode = -1;

static void probe_exec(void) {
    void *p;
    if (g_exec_mode >= 0) {
        return;
    }
    g_exec_mode = 0;
    p = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        return;
    }
    if (mprotect(p, 4096, PROT_READ | PROT_EXEC) == 0) {
        g_exec_mode = 1;
    }
    munmap(p, 4096);
}
#endif

int fjs_pal_supports_exec(void) {
    probe_exec();
    return g_exec_mode > 0;
}

int fjs_pal_supports_dynlib(void) {
#if FAKEJS_FAKECC
    return 0;
#else
    return 1;
#endif
}

void *fjs_pal_alloc_exec(unsigned long size) {
    probe_exec();
    if (g_exec_mode <= 0) {
        return 0;
    }
#if FAKEJS_FAKECC
    {
        void *p = sys_mmap(0, size, g_exec_mode == 2 ? 7 : 3, __fakecc_map_private_anon);
        if (p == 0) {
            g_exec_mode = 0;
        }
        return p;
    }
#else
    {
        void *p = mmap(0, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) {
            return 0;
        }
        return p;
    }
#endif
}

int fjs_pal_protect_exec(void *ptr, unsigned long size) {
    if (g_exec_mode == 2) {
        return 1;
    }
#if FAKEJS_FAKECC
    return __syscall(SYS_MPROTECT, (long)ptr, (long)size, 5L) == 0 ? 1 : 0;
#else
    return mprotect(ptr, size, PROT_READ | PROT_EXEC) == 0 ? 1 : 0;
#endif
}

void fjs_pal_free_exec(void *ptr, unsigned long size) {
    if (ptr == 0) {
        return;
    }
#if FAKEJS_FAKECC
    __syscall(SYS_MUNMAP, (long)ptr, (long)size);
#else
    munmap(ptr, size);
#endif
}

void fjs_pal_flush_icache(void *ptr, unsigned long size) {
#if FAKEJS_FAKECC
    (void)ptr;
    (void)size;
    /* Apple Silicon and x86-64 observe stores without explicit flushes in
     * practice; the fakecc runtime has no cache control primitive. */
#else
#if defined(__APPLE__) && defined(__aarch64__)
    sys_icache_invalidate(ptr, size);
#elif defined(__GNUC__) && (defined(__aarch64__) || defined(__arm__))
    __builtin___clear_cache((char *)ptr, (char *)ptr + size);
#else
    (void)ptr;
    (void)size;
#endif
#endif
}

void *fjs_pal_reserve(unsigned long size) {
#if FAKEJS_FAKECC
    return sys_mmap(0, size, 3, __fakecc_map_private_anon);
#else
    void *p = mmap(0, size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS
#ifdef MAP_NORESERVE
                   | MAP_NORESERVE
#endif
                   , -1, 0);
    if (p == MAP_FAILED) {
        return 0;
    }
    return p;
#endif
}

void *fjs_pal_open_library(const char *path) {
#if FAKEJS_FAKECC
    (void)path;
    return 0;
#else
    return dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
}

void *fjs_pal_sym(void *handle, const char *name) {
#if FAKEJS_FAKECC
    (void)handle;
    (void)name;
    return 0;
#else
    return dlsym(handle, name);
#endif
}

void fjs_pal_close_library(void *handle) {
#if FAKEJS_FAKECC
    (void)handle;
#else
    if (handle != 0) {
        dlclose(handle);
    }
#endif
}

char *fjs_pal_load_file(const char *path, unsigned long *out_length) {
    FILE *f;
    long size;
    char *buf;
    size_t got;
    *out_length = 0;
    f = fopen(path, "rb");
    if (f == 0) {
        return 0;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    size = ftell(f);
    if (size < 0) {
        fclose(f);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    buf = (char *)malloc((size_t)size + 1);
    if (buf == 0) {
        fclose(f);
        return 0;
    }
    got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    buf[got] = 0;
    *out_length = (unsigned long)got;
    return buf;
}

int fjs_pal_write_file(const char *path, const void *data, unsigned long length) {
    FILE *f = fopen(path, "wb");
    size_t wrote;
    if (f == 0) {
        return 0;
    }
    wrote = fwrite(data, 1, (size_t)length, f);
    fclose(f);
    return wrote == (size_t)length ? 1 : 0;
}

const char *fjs_pal_temp_dir(void) {
#if FAKEJS_FAKECC
    return "/tmp";
#else
    const char *t = getenv("TMPDIR");
    if (t != 0 && t[0] != 0) {
        return t;
    }
    return "/tmp";
#endif
}

/* Run a child process synchronously; returns its exit code, or -1 if it
 * could not be started. stderr of the child is appended to err_buf. */
int fjs_pal_run(const char *const *argv, char *const *envp) {
#if FAKEJS_FAKECC
    (void)argv;
    (void)envp;
    return -1;
#else
    pid_t pid;
    int status = 0;
    (void)envp;
    pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, 1);
            close(devnull);
        }
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
#endif
}

int fjs_pal_env(const char *name, char *buf, unsigned long cap) {
    const char *v = getenv(name);
    unsigned long n;
    if (v == 0) {
        return 0;
    }
    n = strlen(v);
    if (n + 1 > cap) {
        return 0;
    }
    memcpy(buf, v, n + 1);
    return 1;
}

/* Compiler command used by the C-generating execution backends. Each can be
 * overridden with FJS_<NAME> so a host can point at a specific toolchain. */
const char *fjs_pal_cc_path(int backend) {
    static char bufs[5][512];
    const char *env_name;
    const char *fallback;
    int slot;
    switch (backend) {
    case FJS_BACKEND_FAKECC: env_name = "FJS_FAKECC"; fallback = "fakecc"; slot = 0; break;
    case FJS_BACKEND_TCC: env_name = "FJS_TCC"; fallback = "tcc"; slot = 1; break;
    case FJS_BACKEND_GCC: env_name = "FJS_GCC"; fallback = "gcc"; slot = 2; break;
    default: env_name = "FJS_CLANG"; fallback = "clang"; slot = 3; break;
    }
    if (fjs_pal_env(env_name, bufs[slot], sizeof bufs[slot]) && bufs[slot][0] != 0) {
        return bufs[slot];
    }
    return fallback;
}
