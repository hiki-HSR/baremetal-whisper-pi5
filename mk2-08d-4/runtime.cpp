// Isolate newlib math errno without changing Core 0's newlib reentrancy state.
// The worker's permitted operator paths may use libm but must not use general libc.
#include "bridge.h"
#include "workers.h"

#include <cstddef>

extern "C" int *__real___errno();

extern "C" int *__wrap___errno()
{
    struct alignas(64) ErrnoSlot { int value; };
    static ErrnoSlot workerErrno[CORES - 1]{};
    const unsigned core = HardwareCore();
    return core > 0 && core < CORES ? &workerErrno[core - 1].value : __real___errno();
}

// Catch accidental entries before the worker can touch the heap or C++ runtime.
#define MK2_GUARD(result, name, declaration, arguments) \
    extern "C" result __real_##name declaration; \
    extern "C" result __wrap_##name declaration { \
        mk2_worker_runtime(#name); \
        return __real_##name arguments; \
    }

MK2_GUARD(void *, malloc, (std::size_t size), (size))
MK2_GUARD(void *, calloc, (std::size_t count, std::size_t size), (count, size))
MK2_GUARD(void *, realloc, (void *ptr, std::size_t size), (ptr, size))
MK2_GUARD(void, free, (void *ptr), (ptr))
MK2_GUARD(void *, memalign, (std::size_t alignment, std::size_t size), (alignment, size))
MK2_GUARD(void *, aligned_alloc, (std::size_t alignment, std::size_t size), (alignment, size))
MK2_GUARD(int, posix_memalign, (void **ptr, std::size_t alignment, std::size_t size), (ptr, alignment, size))
MK2_GUARD(void *, __cxa_allocate_exception, (std::size_t size), (size))
MK2_GUARD(int, __cxa_guard_acquire, (uint64_t *guard), (guard))
