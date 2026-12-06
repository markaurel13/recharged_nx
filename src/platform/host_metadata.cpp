#include "platform/host_metadata.h"

#include <cstddef>
#include <new>

// Compile and link this provider outside the original-game module. Its standard
// operators belong to the host; importing these functions never imports the
// host's C++ allocator or container objects into the game's source graph.

namespace
{
// The game's memory-ownership registry allocates and frees about 5000 small
// nodes here in every match frame. Freed blocks wait in size-class lists for
// the next request instead of going back to the C library.
constexpr std::size_t kHeader = alignof(std::max_align_t);
constexpr std::size_t kGranule = 16;
constexpr std::size_t kSmallClasses = 64; // blocks up to 1 KiB (1..64)
constexpr std::size_t kLargeClasses = 4;  // 2 KiB, 4 KiB, 8 KiB, 16 KiB (65..68)
constexpr std::size_t kClasses = kSmallClasses + kLargeClasses;
struct FreeBlock
{
    FreeBlock* next;
};
// Per thread, without a lock; a thread that ends gives its blocks back. A
// list keeps at most kKept blocks, so a thread that frees what others
// allocated does not collect them without end.
constexpr unsigned kKept = 8192;
constexpr unsigned kLargeKept = 64;
// Set once the thread's pool is gone (thread or process exit): later blocks
// go straight to the C library.
thread_local bool tPoolGone = false;
struct ThreadPool;
// Plain POD pointer avoids a non-trivial TLS init guard call on every fast-path alloc/free.
thread_local ThreadPool* tPoolPtr = nullptr;
struct ThreadPool
{
    FreeBlock* free[kClasses + 1] = {};
    unsigned count[kClasses + 1] = {};
    ~ThreadPool()
    {
        tPoolGone = true;
        tPoolPtr = nullptr;
        for (auto* block : free)
            while (block)
            {
                auto* next = block->next;
                ::operator delete(reinterpret_cast<unsigned char*>(block) - kHeader);
                block = next;
            }
    }
};

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
ThreadPool* InitThreadPool()
{
    if (tPoolGone) return nullptr;
    thread_local ThreadPool pool;
    tPoolPtr = &pool;
    return &pool;
}

inline std::size_t SizeClassFor(std::size_t bytes) noexcept
{
    if (bytes <= kSmallClasses * kGranule)
        return bytes == 0 ? 1 : (bytes + kGranule - 1) / kGranule;
    if (bytes <= 2048) return kSmallClasses + 1;
    if (bytes <= 4096) return kSmallClasses + 2;
    if (bytes <= 8192) return kSmallClasses + 3;
    if (bytes <= 16384) return kSmallClasses + 4;
    return kClasses + 1;
}

inline std::size_t PayloadForClass(std::size_t sizeClass) noexcept
{
    if (sizeClass <= kSmallClasses) return sizeClass * kGranule;
    return std::size_t{1024} << (sizeClass - kSmallClasses);
}
}

extern "C" void* ChargedNativeMetadataAllocate(std::size_t bytes)
{
    ThreadPool* pool = tPoolPtr;
    if (!pool) pool = InitThreadPool();
    const std::size_t sizeClass = !pool ? kClasses + 1 : SizeClassFor(bytes);
    if (sizeClass <= kClasses)
    {
        if (FreeBlock* block = pool->free[sizeClass])
        {
            pool->free[sizeClass] = block->next;
            --pool->count[sizeClass];
            return block;
        }
    }
    // The header keeps the size class (0: not pooled) in front of the block.
    const std::size_t payload = sizeClass <= kClasses ? PayloadForClass(sizeClass) : bytes;
    auto* raw = static_cast<unsigned char*>(::operator new(payload + kHeader));
    *reinterpret_cast<std::size_t*>(raw) = sizeClass <= kClasses ? sizeClass : 0;
    return raw + kHeader;
}

extern "C" void ChargedNativeMetadataRelease(void* pointer) noexcept
{
    if (pointer == nullptr) return;
    auto* raw = static_cast<unsigned char*>(pointer) - kHeader;
    const std::size_t sizeClass = *reinterpret_cast<const std::size_t*>(raw);
    ThreadPool* pool = tPoolPtr;
    if (sizeClass == 0 || !pool || tPoolGone)
    {
        ::operator delete(raw);
        return;
    }
    const unsigned cap = sizeClass <= kSmallClasses ? kKept : kLargeKept;
    if (pool->count[sizeClass] >= cap)
    {
        ::operator delete(raw);
        return;
    }
    auto* block = static_cast<FreeBlock*>(pointer);
    block->next = pool->free[sizeClass];
    pool->free[sizeClass] = block;
    ++pool->count[sizeClass];
}
