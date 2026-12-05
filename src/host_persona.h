/* Host threads, a lock and a sleep for Persona's own host code (audio output,
 * the stall watch, the game's thread beside the SDL3 window): Win32 or POSIX. */
#ifndef HOST_PERSONA_H
#define HOST_PERSONA_H

#include <stddef.h>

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
#include <time.h>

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

#endif
