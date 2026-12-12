#ifndef THREAD_UTILS_HPP
#define THREAD_UTILS_HPP

#include <iostream>
#include <cstdint>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #ifdef _MSC_VER
        #include <immintrin.h>
    #endif
#else
    #include <pthread.h>
    #include <sched.h>
#endif

namespace ThreadUtils {

    // Pins the calling thread strictly to a specific logical CPU core
    inline bool pin_thread_to_core(int core_id) noexcept {
        if (core_id < 0) return false;

#ifdef _WIN32
        if (core_id >= 64) return false;
        DWORD_PTR mask = (static_cast<DWORD_PTR>(1) << core_id);
        DWORD_PTR prev = SetThreadAffinityMask(GetCurrentThread(), mask);
        if (prev == 0) {
            std::cerr << "Failed to pin Win32 thread to core " << core_id
                      << ". Error code: " << GetLastError() << std::endl;
            return false;
        }
        return true;
#else
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(core_id, &cpuset);

        pthread_t current_thread = pthread_self();
        int rc = pthread_setaffinity_np(current_thread, sizeof(cpu_set_t), &cpuset);
        if (rc != 0) {
            std::cerr << "Failed to pin POSIX thread to core " << core_id
                      << ". Error code: " << rc << std::endl;
            return false;
        }
        return true;
#endif
    }

    inline void cpu_relax() noexcept {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
        _mm_pause();
#elif defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#elif defined(__aarch64__)
        asm volatile("yield" ::: "memory");
#endif
    }

}

#endif
