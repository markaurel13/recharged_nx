#include "platform/host_metadata.h"

#include <cstddef>
#include <new>
#if defined(__GNUC__) || defined(__clang__)
#include <pthread.h>
#endif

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
constexpr std::size_t kClasses = 64; // blocks up to 1 KiB
struct FreeBlock
{
    FreeBlock* next;
};
// Per thread, without a lock; a thread that ends gives its blocks back. A
// list keeps at most kKept blocks, so a thread that frees what others
// allocated does not collect them without end.
constexpr unsigned kKept = 8192;

#if defined(__GNUC__) || defined(__clang__)
// POD __thread storage lives in .tbss with no C++ dynamic TLS guard on every
// call; cleanup on thread exit is registered once per thread via pthread_key.
__thread FreeBlock* tFree[kClasses + 1] = {};
__thread unsigned tCount[kClasses + 1] = {};
__thread bool tPoolGone = false;
__thread bool tCleanupRegistered = false;
pthread_once_t gCleanupKeyOnce = PTHREAD_ONCE_INIT;
pthread_key_t gCleanupKey{};

void DrainThreadPool(void*)
{
    tPoolGone = true;
    for (std::size_t i = 0; i <= kClasses; ++i)
    {
        FreeBlock* block = tFree[i];
        tFree[i] = nullptr;
        tCount[i] = 0;
        while (block)
        {
            FreeBlock* next = block->next;
            ::operator delete(reinterpret_cast<unsigned char*>(block) - kHeader);
            block = next;
        }
    }
}

void CreateCleanupKey()
{
    pthread_key_create(&gCleanupKey, DrainThreadPool);
}

[[gnu::noinline]] void RegisterThreadCleanup()
{
    tCleanupRegistered = true;
    pthread_once(&gCleanupKeyOnce, CreateCleanupKey);
    pthread_setspecific(gCleanupKey, reinterpret_cast<void*>(1));
}
}

extern "C" void* ChargedNativeMetadataAllocate(std::size_t bytes)
{
    if (bytes <= kClasses * kGranule)
    {
        const std::size_t sizeClass = bytes == 0 ? 1 : (bytes + kGranule - 1) / kGranule;
        if (FreeBlock* block = tFree[sizeClass])
        {
            tFree[sizeClass] = block->next;
            --tCount[sizeClass];
            return block;
        }
        if (!tPoolGone)
        {
            auto* raw = static_cast<unsigned char*>(::operator new(sizeClass * kGranule + kHeader));
            *reinterpret_cast<std::size_t*>(raw) = sizeClass;
            return raw + kHeader;
        }
    }
    auto* raw = static_cast<unsigned char*>(::operator new(bytes + kHeader));
    *reinterpret_cast<std::size_t*>(raw) = 0;
    return raw + kHeader;
}

extern "C" void ChargedNativeMetadataRelease(void* pointer) noexcept
{
    if (pointer == nullptr) return;
    auto* raw = static_cast<unsigned char*>(pointer) - kHeader;
    const std::size_t sizeClass = *reinterpret_cast<const std::size_t*>(raw);
    if (sizeClass == 0 || tPoolGone || tCount[sizeClass] >= kKept)
    {
        ::operator delete(raw);
        return;
    }
    if (!tCleanupRegistered) RegisterThreadCleanup();
    auto* block = static_cast<FreeBlock*>(pointer);
    block->next = tFree[sizeClass];
    tFree[sizeClass] = block;
    ++tCount[sizeClass];
}
#else
// Set once the thread's pool is gone (thread or process exit): later blocks
// go straight to the C library.
thread_local bool tPoolGone = false;
struct ThreadPool
{
    FreeBlock* free[kClasses + 1] = {};
    unsigned count[kClasses + 1] = {};
    ~ThreadPool()
    {
        tPoolGone = true;
        for (auto* block : free)
            while (block)
            {
                auto* next = block->next;
                ::operator delete(reinterpret_cast<unsigned char*>(block) - kHeader);
                block = next;
            }
    }
};
thread_local ThreadPool tPool;
}

extern "C" void* ChargedNativeMetadataAllocate(std::size_t bytes)
{
    const std::size_t sizeClass = tPoolGone ? kClasses + 1 : bytes == 0 ? 1 : (bytes + kGranule - 1) / kGranule;
    if (sizeClass <= kClasses)
    {
        if (FreeBlock* block = tPool.free[sizeClass])
        {
            tPool.free[sizeClass] = block->next;
            --tPool.count[sizeClass];
            return block;
        }
    }
    // The header keeps the size class (0: not pooled) in front of the block.
    const std::size_t payload = sizeClass <= kClasses ? sizeClass * kGranule : bytes;
    auto* raw = static_cast<unsigned char*>(::operator new(payload + kHeader));
    *reinterpret_cast<std::size_t*>(raw) = sizeClass <= kClasses ? sizeClass : 0;
    return raw + kHeader;
}

extern "C" void ChargedNativeMetadataRelease(void* pointer) noexcept
{
    if (pointer == nullptr) return;
    auto* raw = static_cast<unsigned char*>(pointer) - kHeader;
    const std::size_t sizeClass = *reinterpret_cast<const std::size_t*>(raw);
    if (sizeClass == 0 || tPoolGone || tPool.count[sizeClass] >= kKept)
    {
        ::operator delete(raw);
        return;
    }
    auto* block = static_cast<FreeBlock*>(pointer);
    block->next = tPool.free[sizeClass];
    tPool.free[sizeClass] = block;
    ++tPool.count[sizeClass];
}
#endif
