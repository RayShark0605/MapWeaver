#pragma once

/* 私有解码后端不更改 CPU 探测回调。每张 DSP 表只初始化一次；不同会话的图像解码本身不串行。 */
#undef WEBP_DSP_INIT_FUNC
#if defined(_WIN32)
#include <windows.h>
#define WEBP_DSP_INIT_FUNC(name)                                                    \
    static void name##_body(void);                                                  \
    static BOOL CALLBACK name##_once_callback(PINIT_ONCE once, PVOID arg, PVOID* context) \
    {                                                                               \
        (void)once;                                                                 \
        (void)arg;                                                                  \
        (void)context;                                                              \
        name##_body();                                                              \
        return TRUE;                                                                \
    }                                                                               \
    void name(void)                                                                 \
    {                                                                               \
        static INIT_ONCE once = INIT_ONCE_STATIC_INIT;                              \
        (void)InitOnceExecuteOnce(&once, name##_once_callback, NULL, NULL);          \
    }                                                                               \
    static void name##_body(void)
#else
#include <pthread.h>
#define WEBP_DSP_INIT_FUNC(name)                         \
    static void name##_body(void);                       \
    void name(void)                                      \
    {                                                    \
        static pthread_once_t once = PTHREAD_ONCE_INIT;  \
        (void)pthread_once(&once, name##_body);          \
    }                                                    \
    static void name##_body(void)
#endif
