// Process setup and teardown on Horizon, in libnx's hooks around main(),
// adapted from new-coke's Strikers port (CC0).
#include "platform/switch/nx_init.h"
#include "Game/Task/GameTaskState.h"
#include "platform/switch/sqlite_vfs.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <pthread.h>
#include <string>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <switch.h>

// Raise libnx's nvservices transfer memory (weak default 8 MiB, ~4000 NvMap handles)
// so large texture/shader pools never hit 0x235C (LibnxNvidiaError_SharedMemoryTooSmall).
extern "C" u32 __nx_nv_transfermem_size = 16u * 1024u * 1024u;
extern "C" void charged_switch_init_fast_alloc(void);

namespace
{
int g_nxlink = -1;
bool g_boosted = false;

// Boost mode runs the CPU at 1785 MHz instead of 1020 and slows the GPU.
void SetCpuBoost(bool on)
{
    if (on == g_boosted) return;
    if (R_FAILED(appletSetCpuBoostMode(on ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal))) return;
    g_boosted = on;
    std::fprintf(stderr, "CPU boost: %s\n", on ? "on" : "off");
}

// Official Nintendo Switch handheld performance profile: CPU 1020 MHz, GPU 384 MHz, EMC 1331 MHz.
constexpr u32 kHandheldGpu384Config = 0x00020004u;

void ConfigureHandheldGpu384()
{
    if (R_FAILED(apmInitialize()))
    {
        std::fprintf(stderr, "[switch-clock] apmInitialize failed\n");
        return;
    }
    const Result setRc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, kHandheldGpu384Config);
    apmExit();
    u32 curCfg = 0;
    const Result getRc = appletGetCurrentPerformanceConfiguration(&curCfg);
    std::fprintf(stderr, "[switch-clock] set 0x%08X rc=0x%X, current=0x%08X rc=0x%X\n",
                 kHandheldGpu384Config, setRc, curCfg, getRc);
}

#include "platform/switch/forwarder_npdm.inc"

std::atomic<int> g_sys_state{0};
std::atomic<unsigned> g_process_mask{0x7};
std::atomic<int> g_system_core{-1};
std::atomic<unsigned> g_strip_mask{0};
std::mutex g_sys_mutex;
std::string g_npdm_status = "not checked";

void ReadSystemCore()
{
    u64 mask = 0;
    if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) || mask == 0)
        mask = 0x7;
    mask &= 0xFu;
    const int top = (__builtin_popcountll(mask) >= 4) ? (63 - __builtin_clzll(mask)) : -1;
    g_process_mask.store(static_cast<unsigned>(mask), std::memory_order_relaxed);
    g_system_core.store(top, std::memory_order_relaxed);
    g_strip_mask.store(top >= 0 ? (1u << top) : 0u, std::memory_order_relaxed);
    g_sys_state.store(1, std::memory_order_release);
}

void EnsureSystemCore()
{
    if (g_sys_state.load(std::memory_order_acquire) == 0)
    {
        std::lock_guard<std::mutex> lock(g_sys_mutex);
        if (g_sys_state.load(std::memory_order_relaxed) == 0) ReadSystemCore();
    }
}
}

extern "C" int __system_argc;
extern "C" char** __system_argv;
extern "C" void userAppInit(void);

namespace
{
Handle g_main_thread = INVALID_HANDLE;
std::mutex g_threads_lock;
Handle g_created_handles[32]{};
int g_created_count = 0;
std::atomic<bool> g_sampler_started{false};
std::atomic<bool> g_sampler_stop{false};
std::atomic<bool> g_in_match{false};
std::thread g_sampler_thread;

struct PcBucket {
    u64 addr;
    u32 hits;
};

void RecordPc(PcBucket* table, int cap, u64 addr) noexcept
{
    if (!addr) return;
    for (int i = 0; i < cap; ++i)
    {
        if (table[i].addr == addr) { ++table[i].hits; return; }
        if (table[i].addr == 0) { table[i].addr = addr; table[i].hits = 1; return; }
    }
}

void DumpTopPcs(const char* tag, PcBucket* table, int cap, u32 total, u64 base, u64 ref) noexcept
{
    if (total == 0) return;
    char buf[1536];
    int n = std::snprintf(buf, sizeof(buf), "[%s] base=0x%llx ref=0x%llx total=%u", tag,
                          static_cast<unsigned long long>(base),
                          static_cast<unsigned long long>(ref), total);
    for (int k = 0; k < 20 && n > 0 && n < static_cast<int>(sizeof(buf)) - 32; ++k)
    {
        int best = -1;
        for (int i = 0; i < cap && table[i].addr != 0; ++i)
        {
            if (best < 0 || table[i].hits > table[best].hits) best = i;
        }
        if (best < 0 || table[best].hits == 0) break;
        const u64 off = table[best].addr >= base ? (table[best].addr - base) : table[best].addr;
        n += std::snprintf(buf + n, sizeof(buf) - static_cast<std::size_t>(n),
                           " 0x%llx:%u", static_cast<unsigned long long>(off), table[best].hits);
        table[best].hits = 0;
    }
    std::fprintf(stderr, "%s\n", buf);
    std::memset(table, 0, sizeof(PcBucket) * static_cast<std::size_t>(cap));
}

bool InRange(u64 addr, u64 start, u64 size) noexcept
{
    return addr >= start && addr < start + size;
}

void SamplerLoop() noexcept
{
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 0x4u);
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3A);
    const u64 ref = reinterpret_cast<u64>(&userAppInit);
    MemoryInfo mem{};
    u32 pageinfo = 0;
    u64 base = ref;
    u64 codeEnd = ref;
    if (R_SUCCEEDED(svcQueryMemory(&mem, &pageinfo, ref)))
    {
        base = mem.addr;
        codeEnd = mem.addr + mem.size;
    }
    const u64 fnWaitKey = reinterpret_cast<u64>(&svcWaitProcessWideKeyAtomic);
    const u64 fnSleep = reinterpret_cast<u64>(&svcSleepThread);
    const u64 fnSync = reinterpret_cast<u64>(&svcSendSyncRequest);
    const u64 fnArbLock = reinterpret_cast<u64>(&svcArbitrateLock);
    const u64 fnMutexLock = reinterpret_cast<u64>(&mutexLock);
    const u64 fnMemmove = reinterpret_cast<u64>(static_cast<void* (*)(void*, const void*, std::size_t)>(&std::memmove));
    const u64 fnMemcpy = reinterpret_cast<u64>(static_cast<void* (*)(void*, const void*, std::size_t)>(&std::memcpy));

    auto recordSample = [&](const ThreadContext& ctx, PcBucket* all, PcBucket* act, PcBucket* lr,
                            u32& totalAll, u32& totalAct, u32& totalLr) noexcept {
        constexpr int kCap = 2048;
        const u64 pc = ctx.pc.x & ~3ULL;
        const u64 caller = ctx.lr & ~3ULL;
        RecordPc(all, kCap, pc);
        ++totalAll;
        if (!InRange(pc, fnWaitKey, 0x20) && !InRange(pc, fnSleep, 0x20))
        {
            RecordPc(act, kCap, pc);
            ++totalAct;
            if (InRange(pc, fnSync, 0x20) || InRange(pc, fnArbLock, 0x20) ||
                InRange(pc, fnMutexLock, 0x80) || InRange(pc, fnMemmove, 0x400) ||
                InRange(pc, fnMemcpy, 0x400))
            {
                RecordPc(lr, kCap, caller);
                ++totalLr;
            }
        }
    };

    constexpr int kCap = 2048;
    static PcBucket mainPc[kCap]{}, mainAct[kCap]{}, mainLr[kCap]{}, mainArb[kCap]{};
    static PcBucket fifoPc[kCap]{}, fifoAct[kCap]{}, fifoLr[kCap]{};
    u32 mainTotal = 0, mainActTotal = 0, mainLrTotal = 0, mainArbTotal = 0;
    u32 fifoTotal = 0, fifoActTotal = 0, fifoLrTotal = 0;
    u32 windowsDumped = 0;
    Handle fifoHandle = INVALID_HANDLE;
    // Wait 3s after boot so we capture main menu & stadium preview instead of initial fade.
    svcSleepThread(3000000000LL);
    while (!g_sampler_stop.load(std::memory_order_acquire) && windowsDumped < 40)
    {
        const bool inMatch = g_in_match.load(std::memory_order_acquire);
        if (!inMatch)
        {
            svcSleepThread(100000000LL);
            continue;
        }
        svcSleepThread(2000000LL);
        if (g_main_thread != INVALID_HANDLE)
        {
            if (R_SUCCEEDED(svcSetThreadActivity(g_main_thread, ThreadActivity_Paused)))
            {
                ThreadContext ctx{};
                if (R_SUCCEEDED(svcGetThreadContext3(&ctx, g_main_thread)))
                {
                    recordSample(ctx, mainPc, mainAct, mainLr, mainTotal, mainActTotal, mainLrTotal);
                    const u64 pc = ctx.pc.x & ~3ULL;
                    if (InRange(pc, fnArbLock, 0x20) || InRange(pc, fnMutexLock, 0x80))
                    {
                        MemoryInfo spMem{};
                        u32 spPi = 0;
                        if ((ctx.sp & 7ULL) == 0 && R_SUCCEEDED(svcQueryMemory(&spMem, &spPi, ctx.sp)) &&
                            (spMem.perm & Perm_Rw) == Perm_Rw && ctx.sp >= spMem.addr &&
                            ctx.sp + 256 <= spMem.addr + spMem.size)
                        {
                            const u64* stk = reinterpret_cast<const u64*>(ctx.sp);
                            int found = 0;
                            for (int i = 0; i < 32 && found < 2; ++i)
                            {
                                const u64 w = stk[i] & ~3ULL;
                                if (w >= base && w < codeEnd && !InRange(w, fnArbLock, 0x40) &&
                                    !InRange(w, fnMutexLock, 0x100))
                                {
                                    RecordPc(mainArb, kCap, w);
                                    ++mainArbTotal;
                                    ++found;
                                }
                            }
                        }
                    }
                }
                svcSetThreadActivity(g_main_thread, ThreadActivity_Runnable);
            }
        }
        if (fifoHandle == INVALID_HANDLE)
        {
            std::lock_guard<std::mutex> lock(g_threads_lock);
            for (int i = 0; i < g_created_count; ++i)
            {
                s32 pref = 0;
                u64 mask = 0;
                if (R_SUCCEEDED(svcGetThreadCoreMask(&pref, &mask, g_created_handles[i])) && (mask & 0xFu) == 0x2u)
                {
                    fifoHandle = g_created_handles[i];
                    break;
                }
            }
        }
        if (fifoHandle != INVALID_HANDLE)
        {
            if (R_SUCCEEDED(svcSetThreadActivity(fifoHandle, ThreadActivity_Paused)))
            {
                ThreadContext ctx{};
                if (R_SUCCEEDED(svcGetThreadContext3(&ctx, fifoHandle)))
                    recordSample(ctx, fifoPc, fifoAct, fifoLr, fifoTotal, fifoActTotal, fifoLrTotal);
                svcSetThreadActivity(fifoHandle, ThreadActivity_Runnable);
            }
        }
        if (mainTotal >= 2000)
        {
            const char* mode = inMatch ? "match" : "fe";
            char tag[32];
            std::snprintf(tag, sizeof(tag), "pc-%s-main-act", mode);
            DumpTopPcs(tag, mainAct, kCap, mainActTotal, base, ref);
            std::snprintf(tag, sizeof(tag), "pc-%s-main-lr", mode);
            DumpTopPcs(tag, mainLr, kCap, mainLrTotal, base, ref);
            std::snprintf(tag, sizeof(tag), "pc-%s-main-arb", mode);
            DumpTopPcs(tag, mainArb, kCap, mainArbTotal, base, ref);
            std::snprintf(tag, sizeof(tag), "pc-%s-fifo-act", mode);
            DumpTopPcs(tag, fifoAct, kCap, fifoActTotal, base, ref);
            std::snprintf(tag, sizeof(tag), "pc-%s-fifo-lr", mode);
            DumpTopPcs(tag, fifoLr, kCap, fifoLrTotal, base, ref);
            std::memset(mainPc, 0, sizeof(mainPc));
            std::memset(mainAct, 0, sizeof(mainAct));
            std::memset(mainLr, 0, sizeof(mainLr));
            std::memset(mainArb, 0, sizeof(mainArb));
            std::memset(fifoPc, 0, sizeof(fifoPc));
            std::memset(fifoAct, 0, sizeof(fifoAct));
            std::memset(fifoLr, 0, sizeof(fifoLr));
            mainTotal = mainActTotal = mainLrTotal = mainArbTotal = 0;
            fifoTotal = fifoActTotal = fifoLrTotal = 0;
            ++windowsDumped;
        }
    }
}

bool SphairaForwarderOfThisNro(u64 program)
{
    if (__system_argc <= 0 || !__system_argv || !__system_argv[0] || !__system_argv[0][0]) return false;
    const std::string path = __system_argv[0];
    const std::string rooted = path.rfind("sdmc:", 0) == 0 ? path.substr(5) : path;
    for (const std::string& p : {std::string("sdmc:") + rooted, rooted})
    {
        const std::string hashed = p + p;
        u64 digest[4] = {};
        sha256CalculateHash(digest, hashed.data(), hashed.size());
        const u64 h = digest[0];
        if (program == (0x0500000000000000ull | (h & 0x00FFFFFFFFFFF000ull)) ||
            program == (0x0100000000000000ull | (h & 0x00FFFFFFFFFFE000ull)))
            return true;
    }
    return false;
}

void EnsureForwarderNpdm()
{
    u64 program = 0;
    if (R_FAILED(svcGetInfo(&program, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) ||
        !SphairaForwarderOfThisNro(program))
    {
        char text[128];
        std::snprintf(text, sizeof(text), "not written (running as %016llX)",
                      static_cast<unsigned long long>(program));
        g_npdm_status = text;
        return;
    }
    unsigned char npdm[sizeof(kForwarderNpdm)];
    std::memcpy(npdm, kForwarderNpdm, sizeof(npdm));
    std::memcpy(npdm + kForwarderNpdmAci0 + 0x10, &program, 8);
    std::memcpy(npdm + kForwarderNpdmAcid + 0x210, &program, 8);
    std::memcpy(npdm + kForwarderNpdmAcid + 0x218, &program, 8);
    char dir[96], path[128];
    std::snprintf(dir, sizeof(dir), "sdmc:/atmosphere/contents/%016llX/exefs",
                  static_cast<unsigned long long>(program));
    std::snprintf(path, sizeof(path), "%s/main.npdm", dir);
    if (FILE* f = std::fopen(path, "rb"))
    {
        unsigned char have[sizeof(npdm) + 1];
        const std::size_t n = std::fread(have, 1, sizeof(have), f);
        std::fclose(f);
        if (n == sizeof(npdm) && std::memcmp(have, npdm, sizeof(npdm)) == 0)
        {
            g_npdm_status = std::string("in place: ") + path;
            return;
        }
    }
    char part[96];
    for (const char* sub : {"sdmc:/atmosphere", "sdmc:/atmosphere/contents"}) mkdir(sub, 0777);
    std::snprintf(part, sizeof(part), "sdmc:/atmosphere/contents/%016llX",
                  static_cast<unsigned long long>(program));
    mkdir(part, 0777);
    mkdir(dir, 0777);
    FILE* f = std::fopen(path, "wb");
    const bool ok = f && std::fwrite(npdm, 1, sizeof(npdm), f) == sizeof(npdm);
    if (f) std::fclose(f);
    g_npdm_status = std::string(ok ? "written (relaunch forwarder for 4 cores): " : "write failed: ") + path;
}
}

extern "C" Result __real_svcSetThreadCoreMask(Handle handle, s32 preferred_core, u32 affinity_mask);

extern "C" Result __wrap_svcSetThreadCoreMask(Handle handle, s32 preferred_core, u32 affinity_mask)
{
    EnsureSystemCore();
    const u32 strip = g_strip_mask.load(std::memory_order_relaxed);
    if (strip != 0 && (affinity_mask & strip) != 0 && (affinity_mask & ~strip) != 0)
    {
        affinity_mask &= ~strip;
        if (preferred_core >= 0 && ((strip >> preferred_core) & 1u) != 0) preferred_core = -1;
    }
    return __real_svcSetThreadCoreMask(handle, preferred_core, affinity_mask);
}

extern "C" void userAppInit(void)
{
    g_main_thread = threadGetCurHandle();
    // Sockets for LAN play, and the console output under `nxlink -s`.
    if (R_SUCCEEDED(socketInitializeDefault())) g_nxlink = nxlinkStdio();

    // Started from the Album, homebrew gets a few hundred MiB: less than the
    // game and its graphics need.
    const AppletType type = appletGetAppletType();
    if (type != AppletType_Application && type != AppletType_SystemApplication)
    {
        ErrorApplicationConfig error;
        if (R_SUCCEEDED(errorApplicationCreate(&error, "Recharged needs the full memory of title mode.",
                "Recharged cannot run from the Album, which limits homebrew to a few hundred MiB.\n\n"
                "Start it from the HOME Menu instead: hold R while starting any game, then pick "
                "Recharged in the Homebrew Menu.")))
            errorApplicationShow(&error);
        std::exit(1);
    }

    // HOME > Close asks the game to close, as closing its window does on PC.
    appletLockExit();
    charged_switch_init_fast_alloc();
    EnsureSystemCore();
    if (const u32 strip = g_strip_mask.load(std::memory_order_relaxed))
    {
        s32 pref = 0;
        u64 curMask = 0;
        if (R_SUCCEEDED(svcGetThreadCoreMask(&pref, &curMask, CUR_THREAD_HANDLE)) &&
            (curMask & strip) != 0 && (curMask & ~u64(strip)) != 0)
            svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, static_cast<u32>(curMask));
    }
    EnsureForwarderNpdm();
    std::fprintf(stderr, "[switch-cores] process cores 0x%X, system core %d; forwarder NPDM %s\n",
                 g_process_mask.load(std::memory_order_relaxed),
                 g_system_core.load(std::memory_order_relaxed), g_npdm_status.c_str());
    ConfigureHandheldGpu384();
#if !defined(MSCHARGED_SWITCH_DEKO3D)
    // NVK lists only the GPUs it calls conformant without this; the Tegra X1
    // is not one of them.
    setenv("NVK_I_WANT_A_BROKEN_VULKAN_DRIVER", "1", 0);
#endif
    if (charged_switch_sqlite_vfs_register() != 0)
        std::fprintf(stderr, "SQLite file layer: registration failed; the shader cache will not be kept\n");
}

extern "C" void charged_switch_end_startup_boost(void)
{
    SetCpuBoost(false);
    u32 curCfg = 0;
    const Result getRc = appletGetCurrentPerformanceConfiguration(&curCfg);
    std::fprintf(stderr, "[switch-clock] post-boost current=0x%08X rc=0x%X\n", curCfg, getRc);
    const char* sampleEnv = std::getenv("RECHARGED_SWITCH_PC_SAMPLE");
    if (sampleEnv && *sampleEnv == '1' && !g_sampler_started.exchange(true, std::memory_order_acq_rel))
    {
        g_sampler_thread = std::thread(SamplerLoop);
    }
}

// The game's loading states show only a loading screen, which hardly uses the
// GPU, while the CPU reads and sets up the next scene.
extern "C" void charged_switch_follow_loading(unsigned task_state)
{
    static bool s_saw_to_game = false;
    constexpr unsigned kLoading =
        TASK_BOOT_TO_FE | TASK_FE_TO_GAME | TASK_GAME_TO_FE | TASK_BOOT_TO_GAME;
    if ((task_state & (TASK_FE_TO_GAME | TASK_BOOT_TO_GAME)) != 0)
        s_saw_to_game = true;
    else if ((task_state & TASK_GAME_TO_FE) != 0)
    {
        s_saw_to_game = false;
        g_in_match.store(false, std::memory_order_release);
    }
    else if ((task_state & kLoading) == 0 && s_saw_to_game)
        g_in_match.store(true, std::memory_order_release);
}

extern "C" void userAppExit(void)
{
    g_sampler_stop.store(true, std::memory_order_release);
    if (g_sampler_thread.joinable()) g_sampler_thread.join();
    SetCpuBoost(false);
    appletUnlockExit();
    if (g_nxlink >= 0) close(g_nxlink);
    socketExit();
}

// Threads that ask for no stack size get 8 MiB: Tint's resolver recurses
// deeply, and libnx's default is far smaller (linked with --wrap=pthread_create).
extern "C" void __real_padUpdate(PadState* pad);
extern "C" void __wrap_padUpdate(PadState* pad)
{
    if (!pad) return;
    u32 styles[4] = {};
    bool hasExternal = false;
    for (int i = 0; i < 8; ++i)
    {
        const u32 s = hidGetNpadStyleSet(static_cast<HidNpadIdType>(HidNpadIdType_No1 + i));
        if (i < 4) styles[i] = s;
        if (s != 0) hasExternal = true;
    }
    const bool savedReadHandheld = pad->read_handheld;
    if (hasExternal) pad->read_handheld = false;
    __real_padUpdate(pad);
    if ((pad->id_mask & 1) != 0)
    {
        static bool loggedOnce = false;
        static u32 prevSig = 0;
        static u64 lastBtnLogTick = 0;
        const u32 sig = (hasExternal ? 1u : 0u)
            | ((savedReadHandheld ? 1u : 0u) << 1)
            | ((pad->active_handheld ? 1u : 0u) << 2)
            | ((styles[0] != 0 ? 1u : 0u) << 3)
            | ((styles[1] != 0 ? 1u : 0u) << 4)
            | (static_cast<u32>(pad->active_id_mask) << 8);
        const u64 now = armGetSystemTick();
        const bool btnPressed = (pad->buttons_cur != 0) && (now - lastBtnLogTick > armGetSystemTickFreq());
        if (!loggedOnce || sig != prevSig || btnPressed)
        {
            loggedOnce = true;
            prevSig = sig;
            if (pad->buttons_cur != 0) lastBtnLogTick = now;
            std::fprintf(stderr,
                "[switch-pad] mask=0x%02x savedHH=%d hasExt=%d activeMask=0x%02x activeHH=%d "
                "hhStyle=0x%x no1..4=(0x%x,0x%x,0x%x,0x%x) btns=0x%llx\n",
                pad->id_mask, savedReadHandheld ? 1 : 0, hasExternal ? 1 : 0,
                pad->active_id_mask, pad->active_handheld ? 1 : 0,
                hidGetNpadStyleSet(HidNpadIdType_Handheld),
                styles[0], styles[1], styles[2], styles[3],
                static_cast<unsigned long long>(pad->buttons_cur));
        }
    }
    pad->read_handheld = savedReadHandheld;
}

extern "C" int __real_pthread_create(pthread_t* thread, const pthread_attr_t* attr, void* (*start)(void*),
    void* arg);

extern "C" int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attr, void* (*start)(void*),
    void* arg)
{
    pthread_attr_t sized;
    std::size_t size = 0;
    if (attr != nullptr)
    {
        sized = *attr;
        pthread_attr_getstacksize(&sized, &size);
    }
    else
        pthread_attr_init(&sized);
    if (size == 0) pthread_attr_setstacksize(&sized, 8u << 20);
    const int rc = __real_pthread_create(thread, &sized, start, arg);
    if (rc == 0 && thread != nullptr && *thread != nullptr)
    {
        std::lock_guard<std::mutex> lock(g_threads_lock);
        if (g_created_count < 32)
            g_created_handles[g_created_count++] = reinterpret_cast<Thread*>(*thread)->handle;
    }
    return rc;
}

// libnx has no thread detach: newlib's pthread_detach fails (ENOSYS), so
// std::thread::detach() throws and the thread object, still joinable, ends the
// program (the freeze watch's did at the game's first frame). A detached
// thread is closed as a join closes it, by the first detach after it ended.
namespace
{
Mutex g_detached_lock;
std::vector<__pthread_t*>* g_detached = nullptr; // never freed: threads may detach while the program exits
}

extern "C" int __syscall_thread_detach(__pthread_t* thread)
{
    // The main thread has no pthread (its pthread_self() is -1).
    if (thread == nullptr || thread == reinterpret_cast<__pthread_t*>(std::intptr_t(-1))) return EINVAL;
    mutexLock(&g_detached_lock);
    int result = 0;
    try
    {
        if (g_detached == nullptr) g_detached = new std::vector<__pthread_t*>;
        auto& threads = *g_detached;
        // libnx's pthread begins with its Thread, whose handle is signalled once it has ended.
        std::size_t kept = 0;
        for (__pthread_t* detached : threads)
        {
            if (R_SUCCEEDED(svcWaitSynchronizationSingle(reinterpret_cast<Thread*>(detached)->handle, 0)))
                __syscall_thread_join(detached);
            else
                threads[kept++] = detached;
        }
        threads.resize(kept);
        threads.push_back(thread);
    }
    catch (const std::bad_alloc&)
    {
        result = ENOMEM;
    }
    mutexUnlock(&g_detached_lock);
    return result;
}

// SDL2's Switch port gives every priority but High (0x2B) Horizon's default
// 0x3B, its audio thread's time-critical one too. That thread mixes little but
// must not wait behind the game's pipeline threads (0x2C, patches/aurora-switch),
// so time-critical becomes High (linked with --wrap=SDL_SYS_SetThreadPriority).
extern "C" int __real_SDL_SYS_SetThreadPriority(int priority);

extern "C" int __wrap_SDL_SYS_SetThreadPriority(int priority)
{
    constexpr int kHigh = 2, kTimeCritical = 3; // SDL2's SDL_ThreadPriority
    EnsureSystemCore();
    if (priority == kTimeCritical && g_system_core.load(std::memory_order_relaxed) == 3)
    {
        if (R_SUCCEEDED(__real_svcSetThreadCoreMask(CUR_THREAD_HANDLE, 3, 0x8u)))
        {
            svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2A);
            return 0;
        }
    }
    return __real_SDL_SYS_SetThreadPriority(priority == kTimeCritical ? kHigh : priority);
}

// Horizon renames only onto a free name; POSIX replaces an existing file. The
// NAND backing, settings and logs write a new file and rename it over the old
// one, as the game's saves do (linked with --wrap=rename). Not atomic here: the
// old file is removed first.
extern "C" int __real_rename(const char* old_path, const char* new_path);

extern "C" int __wrap_rename(const char* old_path, const char* new_path)
{
    if (__real_rename(old_path, new_path) == 0) return 0;
    const int error = errno;
    struct stat source{}, target{};
    if (stat(old_path, &source) != 0 || !S_ISREG(source.st_mode) || stat(new_path, &target) != 0 ||
        !S_ISREG(target.st_mode))
    {
        errno = error;
        return -1;
    }
    if (unlink(new_path) != 0) return -1;
    return __real_rename(old_path, new_path);
}

// The working folder is the .nro's folder on the SD card, which libnx names
// sdmc:/switch/recharged: std::filesystem takes that for a relative path and
// absolute() puts it in front of itself. Without the device name it is the
// same folder on the card, the default device (linked with --wrap=getcwd).
extern "C" char* __real_getcwd(char* buffer, std::size_t size);

extern "C" char* __wrap_getcwd(char* buffer, std::size_t size)
{
    char* folder = __real_getcwd(buffer, size);
    if (folder != nullptr && std::strncmp(folder, "sdmc:/", 6) == 0)
        std::memmove(folder, folder + 5, std::strlen(folder + 5) + 1);
    return folder;
}

// libnx's abort exits without a report; a fault makes Atmosphère write a
// crash report with the place it happened.
extern "C" [[noreturn]] void abort(void)
{
    std::fflush(nullptr);
    *static_cast<volatile int*>(nullptr) = 0;
    for (;;) {}
}
