/* Host threads, a lock, a sleep and a clock for Persona's own host code (audio output,
 * the stall watch, the game's thread beside the SDL3 window), and UTF-8 paths: Win32 or POSIX. */
#ifndef HOST_PERSONA_H
#define HOST_PERSONA_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <process.h>

typedef SRWLOCK host_lock;
#define HOST_LOCK_INIT SRWLOCK_INIT
static inline void host_lock_take(host_lock *l) { AcquireSRWLockExclusive(l); }
static inline void host_lock_give(host_lock *l) { ReleaseSRWLockExclusive(l); }
static inline void host_sleep_ms(unsigned ms) { Sleep(ms); }

static inline unsigned __stdcall host_trampoline(void *fn) { ((void (*)(void))fn)(); return 0; }
/* Runs fn on a detached thread with `stack` bytes of stack (0: the default). */
static inline int host_thread(void (*fn)(void), size_t stack) {
    uintptr_t h = _beginthreadex(NULL, (unsigned)stack, host_trampoline, (void *)fn,
                                 STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!h) return -1;
    CloseHandle((HANDLE)h);
    return 0;
}
#else
#include <pthread.h>

typedef pthread_mutex_t host_lock;
#define HOST_LOCK_INIT PTHREAD_MUTEX_INITIALIZER
static inline void host_lock_take(host_lock *l) { pthread_mutex_lock(l); }
static inline void host_lock_give(host_lock *l) { pthread_mutex_unlock(l); }
static inline void host_sleep_ms(unsigned ms) {
    struct timespec ts = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static inline void *host_trampoline(void *fn) { ((void (*)(void))fn)(); return NULL; }
static inline int host_thread(void (*fn)(void), size_t stack) {
    pthread_attr_t a;
    pthread_t t;
    if (pthread_attr_init(&a)) return -1;
    if (stack) pthread_attr_setstacksize(&a, stack);
    int rc = pthread_create(&t, &a, host_trampoline, (void *)fn);
    pthread_attr_destroy(&a);
    if (rc) return -1;
    pthread_detach(t);
    return 0;
}
#endif

/* Microseconds on the host's clock. */
static inline uint64_t host_us(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

/* A volume option in percent, 0 to 100; 100 when unset or not a number. */
static inline int host_volume(const char *name) {
    const char *e = getenv(name);
    char *end;
    long v = e ? strtol(e, &end, 10) : 100;
    if (!e || end == e || v > 100) return 100;
    return v < 0 ? 0 : (int)v;
}

/* Paths and variables in UTF-8: on Windows getenv and fopen take only the ANSI code page, the wide calls every character. */
static inline FILE *host_fopen_utf8(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t w[1024], m[8];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) || !MultiByteToWideChar(CP_UTF8, 0, mode, -1, m, 8)) return NULL;
    return _wfopen(w, m);
#else
    return fopen(path, mode);
#endif
}

/* The variable's value, malloc'd, or NULL. */
static inline char *host_getenv_utf8(const char *name) {
#ifdef _WIN32
    wchar_t wname[64];
    const wchar_t *w = MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 64) ? _wgetenv(wname) : NULL;
    int n = w ? WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL) : 0;
    char *s = n > 0 ? malloc((size_t)n) : NULL;
    if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
#else
    const char *e = getenv(name);
    return e ? strdup(e) : NULL;
#endif
}

#endif
