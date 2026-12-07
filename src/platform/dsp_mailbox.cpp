#include "platform/dsp_mailbox.h"
#include "platform/dsp_mailbox_abi.h"
#include "platform/interrupts.h"
#include "platform/interrupt_controller.h"

#include <atomic>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
using namespace mscharged::platform;
struct MailCell {
    std::uint16_t payload_high{},payload_low{};
    bool full{};
    std::uint16_t High() const { return payload_high | (full ? 0x8000u : 0u); }
    std::uint16_t Low() { full=false;return payload_low; }
    void WriteHigh(std::uint16_t value) { payload_high=value&0x7fffu;full=false; }
    void WriteLow(std::uint16_t value) { payload_low=value;full=true; }
};
struct Mailboxes {
    std::mutex mutex;
    std::thread::id owner{};
    NativeInterruptSource interrupt{};
    bool connected{};
    std::uint64_t generation{};
    MailCell to_dsp,from_dsp;
    std::atomic<std::uint64_t> status_atomic{0};
    NativeDSPMailboxService service{};void* service_context{};
};
std::uint64_t PackStatus(const Mailboxes& state) noexcept {
    return ((state.generation&((1ULL<<46)-1))<<18)
        |(state.connected?(1ULL<<17):0ULL)
        |(state.from_dsp.full?(1ULL<<16):0ULL)
        |state.to_dsp.High();
}
void SyncStatus(Mailboxes& state) noexcept {
    state.status_atomic.store(PackStatus(state),std::memory_order_release);
}
Mailboxes& State() { static Mailboxes state;return state; }
void RequireCPU(const Mailboxes& state) {
    if (!state.connected) throw std::logic_error("DSP mailbox transport has no connected device endpoint");
    if (state.owner!=std::this_thread::get_id())
        throw std::logic_error("DSP CPU mailbox access requires the game owner thread");
}
void RequireBackend(const Mailboxes& state,NativeDSPMailboxEndpoint endpoint) {
    if (!state.connected || state.generation!=endpoint.generation)
        throw std::logic_error("DSP mailbox device endpoint is stale or detached");
}
}
void ServiceCPU() {
    auto& state=State();mscharged::platform::NativeDSPMailboxService service{};void* context{};
    {std::lock_guard lock(state.mutex);RequireCPU(state);service=state.service;context=state.service_context;}
    if(service)service(context);
}
extern "C" std::uint16_t ChargedDSPMailToHigh() {
    ServiceCPU();
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    RequireCPU(state);return state.to_dsp.High();
}
extern "C" std::uint16_t ChargedDSPMailFromHigh() {
    ServiceCPU();
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    RequireCPU(state);return state.from_dsp.High();
}
extern "C" std::uint16_t ChargedDSPMailFromLow() {
    ServiceCPU();
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    RequireCPU(state);const auto v=state.from_dsp.Low();SyncStatus(state);return v;
}
extern "C" void ChargedDSPMailToWriteHigh(std::uint16_t value) {
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    RequireCPU(state);state.to_dsp.WriteHigh(value);SyncStatus(state);
}
extern "C" void ChargedDSPMailToWriteLow(std::uint16_t value) {
    NativeInterruptGuard exclusion;auto& state=State();
    { std::lock_guard lock(state.mutex);RequireCPU(state);state.to_dsp.WriteLow(value);SyncStatus(state); }
    ServiceCPU();
}
extern "C" std::uint32_t ChargedDSPRequireMailWord(std::uintptr_t value) {
    if (value>std::numeric_limits<std::uint32_t>::max())
        throw std::overflow_error("DSP mail needs a genuine 32-bit bus address; native pointer mapping is unavailable");
    return static_cast<std::uint32_t>(value);
}
namespace mscharged::platform {
NativeDSPMailboxEndpoint AttachNativeDSPMailboxes() {
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    if (state.connected) {RequireCPU(state);return {state.generation};}
    state.interrupt=GetNativeInterruptSource(__OS_INTERRUPT_DSP_DSP);
    state.owner=std::this_thread::get_id();
    state.to_dsp={};state.from_dsp={};++state.generation;state.connected=true;
    SyncStatus(state);
    return {state.generation};
}
void DetachNativeDSPMailboxes() {
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    if (!state.connected) return;
    RequireCPU(state);
    if(state.service)throw std::logic_error("native DSP mailbox still owns a live processor");
    SetNativeInterruptPending(state.interrupt,false);
    state.connected=false;state.owner={};state.to_dsp={};state.from_dsp={};
    SyncStatus(state);
}
void AttachNativeDSPMailboxService(NativeDSPMailboxEndpoint endpoint,NativeDSPMailboxService service,void* context) {
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    RequireCPU(state);RequireBackend(state,endpoint);
    if(!service||!context||state.service)throw std::logic_error("native DSP mailbox service needs unique actual owner");
    state.service=service;state.service_context=context;
}
void DetachNativeDSPMailboxService(NativeDSPMailboxEndpoint endpoint,void* context) {
    NativeInterruptGuard exclusion;auto& state=State();std::lock_guard lock(state.mutex);
    RequireCPU(state);RequireBackend(state,endpoint);
    if(state.service_context!=context)throw std::logic_error("native DSP mailbox processor identity differs");
    state.service=nullptr;state.service_context=nullptr;
}
void DSPBackendResetMailboxes(NativeDSPMailboxEndpoint endpoint) {
    auto& state=State();std::lock_guard lock(state.mutex);RequireBackend(state,endpoint);
    state.to_dsp={};state.from_dsp={};SyncStatus(state);
}
NativeDSPMailboxStatus GetNativeDSPMailboxStatus() {
    const auto packed=State().status_atomic.load(std::memory_order_acquire);
    return {(packed&(1ULL<<17))!=0,(packed&0x8000u)!=0,(packed&(1ULL<<16))!=0,packed>>18};
}
std::uint16_t DSPBackendMailToHigh(NativeDSPMailboxEndpoint endpoint) {
    const auto packed=State().status_atomic.load(std::memory_order_acquire);
    if ((packed&(1ULL<<17)) && (packed>>18)==endpoint.generation)
        return static_cast<std::uint16_t>(packed&0xffffu);
    auto& state=State();std::lock_guard lock(state.mutex);RequireBackend(state,endpoint);
    return state.to_dsp.High();
}
std::uint16_t DSPBackendMailToLow(NativeDSPMailboxEndpoint endpoint) {
    auto& state=State();std::lock_guard lock(state.mutex);RequireBackend(state,endpoint);
    const auto v=state.to_dsp.Low();SyncStatus(state);return v;
}
std::uint16_t DSPBackendMailFromHigh(NativeDSPMailboxEndpoint endpoint) {
    auto& state=State();std::lock_guard lock(state.mutex);RequireBackend(state,endpoint);
    return state.from_dsp.High();
}
void DSPBackendMailFromWriteHigh(NativeDSPMailboxEndpoint endpoint,std::uint16_t value) {
    auto& state=State();std::lock_guard lock(state.mutex);RequireBackend(state,endpoint);
    state.from_dsp.WriteHigh(value);SyncStatus(state);
}
void DSPBackendMailFromWriteLow(NativeDSPMailboxEndpoint endpoint,std::uint16_t value) {
    auto& state=State();std::lock_guard lock(state.mutex);RequireBackend(state,endpoint);
    state.from_dsp.WriteLow(value);SyncStatus(state);
}
bool DSPBackendSetInterrupt(NativeDSPMailboxEndpoint endpoint,bool asserted) {
    auto& state=State();std::lock_guard lock(state.mutex);RequireBackend(state,endpoint);
    return SetNativeInterruptPending(state.interrupt,asserted);
}
} // namespace mscharged::platform
