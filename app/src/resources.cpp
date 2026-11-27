// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <bit>
#include <cerrno>
#include <localmesh/native.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <sched.h>
#include <sys/resource.h>
#include <sys/sysinfo.h>
#include <unistd.h>
#endif

namespace lm {
namespace {
constexpr uint64_t gib = uint64_t(1024) * 1024 * 1024;
struct Background {
    Json policy;
#ifdef _WIN32
    HANDLE job = nullptr;
    ~Background() {
        if (job)
            CloseHandle(job);
    }
#endif
    Background() {
        policy = {{"priority", "Low"}, {"maxProcessors", 2}, {"sequential", true}};
#ifdef _WIN32
        wchar_t inherited[512]{};
        auto length = GetEnvironmentVariableW(L"LOCALMESH_BACKGROUND_JOB", inherited, 512);
        if (length && length < 512) {
            job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, inherited);
            BOOL belongs = FALSE;
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
            if (!job || !IsProcessInJob(GetCurrentProcess(), job, &belongs) || !belongs ||
                !QueryInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits),
                                           nullptr) ||
                !QueryInformationJobObject(job, JobObjectCpuRateControlInformation, &rate, sizeof(rate),
                                           nullptr) ||
                !(limits.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_AFFINITY) ||
                std::popcount(limits.BasicLimitInformation.Affinity) > 2 ||
                limits.BasicLimitInformation.PriorityClass != BELOW_NORMAL_PRIORITY_CLASS ||
                !(limits.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_JOB_MEMORY) ||
                !limits.JobMemoryLimit || limits.JobMemoryLimit > 16 * gib ||
                !(rate.ControlFlags & JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP) || !rate.CpuRate ||
                rate.CpuRate > 500)
                throw cymcp::Error("ResourcePolicyFailed", "Inherited background job could not be verified");
        } else {
            DWORD_PTR allowed = 0, system = 0, selected = 0;
            if (!GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system))
                throw cymcp::Error("ResourcePolicyFailed", "Cannot inspect CPU affinity");
            for (int bit = int(sizeof(DWORD_PTR) * 8) - 1; bit >= 0 && std::popcount(selected) < 2; bit--)
                if (allowed & (DWORD_PTR(1) << bit))
                    selected |= DWORD_PTR(1) << bit;
            auto name = L"Local\\LocalMeshZML.Background." + std::to_wstring(GetCurrentProcessId());
            job = CreateJobObjectW(nullptr, name.c_str());
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags =
                JOB_OBJECT_LIMIT_AFFINITY | JOB_OBJECT_LIMIT_PRIORITY_CLASS | JOB_OBJECT_LIMIT_JOB_MEMORY;
            limits.BasicLimitInformation.Affinity = selected;
            limits.BasicLimitInformation.PriorityClass = BELOW_NORMAL_PRIORITY_CLASS;
            limits.JobMemoryLimit = 16 * gib;
            JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
            rate.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE | JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            rate.CpuRate = 500; // 5% of the machine, aggregated across the complete process tree.
            if (!selected || !job ||
                !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
                !SetInformationJobObject(job, JobObjectCpuRateControlInformation, &rate, sizeof(rate)) ||
                !AssignProcessToJobObject(job, GetCurrentProcess()) ||
                !SetEnvironmentVariableW(L"LOCALMESH_BACKGROUND_JOB", name.c_str()))
                throw cymcp::Error("ResourcePolicyFailed", "Cannot enforce the background process budget");
        }
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION effective{};
        if (!QueryInformationJobObject(job, JobObjectExtendedLimitInformation, &effective, sizeof(effective),
                                       nullptr) ||
            !SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS) ||
            !SetProcessAffinityMask(GetCurrentProcess(), effective.BasicLimitInformation.Affinity))
            throw cymcp::Error("ResourcePolicyFailed", "Cannot apply process affinity and priority");
        DWORD_PTR mask = 0, system = 0;
        if (!GetProcessAffinityMask(GetCurrentProcess(), &mask, &system))
            throw cymcp::Error("ResourcePolicyFailed", "Cannot verify background affinity");
        policy["processors"] = std::popcount(mask);
        policy["cpuPercentLimit"] = 5;
        policy["committedMemoryLimitBytes"] = 16 * gib;
#else
        cpu_set_t allowed, selected;
        CPU_ZERO(&selected);
        if (sched_getaffinity(0, sizeof(allowed), &allowed))
            throw cymcp::Error("ResourcePolicyFailed", "Cannot inspect CPU affinity");
        int count = 0;
        for (int cpu = CPU_SETSIZE - 1; cpu >= 0 && count < 2; cpu--)
            if (CPU_ISSET(cpu, &allowed)) {
                CPU_SET(cpu, &selected);
                count++;
            }
        errno = 0;
        int priority = getpriority(PRIO_PROCESS, 0);
        if (!count || errno || sched_setaffinity(0, sizeof(selected), &selected) ||
            setpriority(PRIO_PROCESS, 0, std::max(priority, 15)))
            throw cymcp::Error("ResourcePolicyFailed", "Cannot enforce CPU affinity and low priority");
        policy["processors"] = count;
        policy["nice"] = std::max(priority, 15);
        policy["cpuPercentLimit"] = nullptr;
        policy["committedMemoryLimitBytes"] = nullptr;
#endif
    }
};
} // namespace
Json background_policy() {
    static Background background;
    return background.policy;
}
uint64_t available_memory() {
#ifdef _WIN32
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (!GlobalMemoryStatusEx(&memory))
        throw cymcp::Error("ResourcePolicyFailed", "Cannot read available memory");
    return memory.ullAvailPhys;
#else
    std::ifstream file("/proc/meminfo");
    std::string name, unit;
    uint64_t value;
    while (file >> name >> value >> unit)
        if (name == "MemAvailable:")
            return value * 1024;
    throw cymcp::Error("ResourcePolicyFailed", "Cannot read available memory");
#endif
}
uint64_t reserved_memory() {
#ifdef _WIN32
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (!GlobalMemoryStatusEx(&memory))
        throw cymcp::Error("ResourcePolicyFailed", "Cannot read total memory");
    auto total = memory.ullTotalPhys;
#else
    struct sysinfo memory {};
    if (sysinfo(&memory))
        throw cymcp::Error("ResourcePolicyFailed", "Cannot read total memory");
    auto total = uint64_t(memory.totalram) * memory.mem_unit;
#endif
    return std::min<uint64_t>(8 * gib, total / 4);
}
void GenerationMemory::admit(uint64_t available, uint64_t reserve) const {
    if (available < reserve || available - reserve < working_bytes)
        throw cymcp::Error("ResourcePressure",
                           "Not enough free memory to generate while keeping other applications responsive");
}
MemoryWatch::MemoryWatch(const cymcp::Cancellation &cancel)
    : thread_([cancel, pressure = pressure_](std::stop_token stop) {
          int low = 0;
          while (!stop.stop_requested()) {
              try {
                  low = available_memory() < reserved_memory() ? low + 1 : 0;
                  if (low >= 2) {
                      pressure->store(true);
                      cancel.cancel();
                      return;
                  }
              } catch (...) {
                  pressure->store(true);
                  cancel.cancel();
                  return;
              }
              for (int i = 0; i < 10 && !stop.stop_requested(); i++)
                  std::this_thread::sleep_for(std::chrono::milliseconds(100));
          }
      }) {}
} // namespace lm
