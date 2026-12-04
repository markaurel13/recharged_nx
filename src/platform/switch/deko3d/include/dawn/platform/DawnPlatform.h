#ifndef INCLUDE_DAWN_PLATFORM_DAWNPLATFORM_H_
#define INCLUDE_DAWN_PLATFORM_DAWNPLATFORM_H_

#include <webgpu/webgpu.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace dawn::platform {

enum class TraceCategory {
    General,
    Validation,
    Recording,
    GPUWork,
};

class CachingInterface {
  public:
    CachingInterface() = default;
    virtual ~CachingInterface() = default;
    virtual size_t FindKey(std::span<const std::byte> key) = 0;
    virtual size_t LoadData(std::span<const std::byte> key, std::span<std::byte> dest) = 0;
    virtual void StoreData(std::span<const std::byte> key, std::span<const std::byte> src) = 0;
};

class WaitableEvent {
  public:
    WaitableEvent() = default;
    virtual ~WaitableEvent() = default;
    WaitableEvent(const WaitableEvent&) = delete;
    WaitableEvent& operator=(const WaitableEvent&) = delete;
    virtual void Wait() = 0;
    virtual bool IsComplete() = 0;
};

enum class JobStatus {
    Continue,
    Cancelled,
    Completed,
};

class JobHandle {
  public:
    JobHandle() = default;
    virtual ~JobHandle() = default;
    JobHandle(JobHandle&&) = default;
    JobHandle& operator=(JobHandle&&) = default;
    virtual void Cancel() = 0;
    virtual void Join() = 0;
};

using PostWorkerTaskCallback = void (*)(void* userdata);
using PostWorkerJobCallback = JobStatus (*)(void* userdata);

class WorkerTaskPool {
  public:
    WorkerTaskPool() = default;
    virtual ~WorkerTaskPool() = default;
    WorkerTaskPool(const WorkerTaskPool&) = delete;
    WorkerTaskPool& operator=(const WorkerTaskPool&) = delete;
    virtual std::unique_ptr<WaitableEvent> PostWorkerTask(PostWorkerTaskCallback, void* userdata) = 0;
    virtual std::unique_ptr<JobHandle> PostWorkerJob(PostWorkerJobCallback, void*) { return nullptr; }
};

enum class Features {
    kWebGPUUseDXC,
    kWebGPUEnableRangeAnalysisForRobustness,
    kWebGPUUseSpirv14,
    kWebGPUDecomposeUniformBuffers,
    kWebGPUUseHLSL2021,
    kWebGPUUseSpirvReconvergenceMode,
};

class Platform {
  public:
    Platform() = default;
    virtual ~Platform() = default;
    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    virtual const unsigned char* GetTraceCategoryEnabledFlag(TraceCategory) {
        static const unsigned char disabled = 0;
        return &disabled;
    }
    virtual double MonotonicallyIncreasingTime() { return 0.0; }
    virtual uint64_t AddTraceEvent(char, const unsigned char*, const char*, uint64_t, double, int, const char**,
                                   const unsigned char*, const uint64_t*, unsigned char) {
        return 0;
    }
    virtual void HistogramCustomCounts(const char*, int, int, int, int) {}
    virtual void HistogramCustomCountsHPC(const char*, int, int, int, int) {}
    virtual void HistogramEnumeration(const char*, int, int) {}
    virtual void HistogramSparse(const char*, int) {}
    virtual void HistogramBoolean(const char*, bool) {}
    virtual CachingInterface* GetCachingInterface() { return nullptr; }
    virtual std::unique_ptr<WorkerTaskPool> CreateWorkerTaskPool() { return nullptr; }
    virtual bool IsFeatureEnabled(Features) { return false; }
    virtual void ReportProgress() {}
};

}  // namespace dawn::platform

#endif  // INCLUDE_DAWN_PLATFORM_DAWNPLATFORM_H_
