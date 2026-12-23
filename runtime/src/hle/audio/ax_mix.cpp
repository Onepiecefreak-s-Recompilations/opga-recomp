// DSP mailbox and task layer of the DSP HLE (see ax_dsp.h).
//
// The guest talks to the DSP through the SDK's DSP library: DSPAddTask / __DSP_boot_task hand it a task (its IRAM
// image identifies the microcode by HashEctorGuest), DSPSendMailToDSP / DSPCheckMailToDSP / DSPCheckMailFromDSP /
// DSPReadMailFromDSP carry the mails, and __DSPHandler calls the task's init / resume / done callbacks. This file
// keeps that protocol; a command list mailed to a GameCube AX microcode (GOQEAF's sal driver, hash 0x4e8a8b21) is
// mixed by ax_gc.cpp, and the DSP answers with a yield whose resume callback ServiceDeferredCallbacks delivers after the
// AI DMA callback. The mix runs on a worker thread, beside the game as on the console's DSP ([audio] mix_worker = false
// mixes on the guest thread instead). The next command list, the next AI DMA block (audio.cpp) and any change of the DSP
// task wait for it.
#include "ax_dsp.h"

#include "ax_internal.h"
#include "ax_gc.h"

#include "memory.h"
#include "perf_stats.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

namespace AxDspHle {
namespace {

std::filesystem::path FindDspCoefficientRom() {
    if (const auto executableDirectory = RuntimeConfigFile::ExecutableDirectory()) {
        const auto adjacent = *executableDirectory / "dsp_coef.bin";
        if (std::filesystem::is_regular_file(adjacent)) {
            return adjacent;
        }
    }

    for (auto base = std::filesystem::current_path(); !base.empty();) {
        const auto sourceTreeAsset = base / "runtime" / "assets" / "dsp" / "dsp_coef.bin";
        if (std::filesystem::is_regular_file(sourceTreeAsset)) {
            return sourceTreeAsset;
        }
        const auto parent = base.parent_path();
        if (parent == base) {
            break;
        }
        base = parent;
    }

    throw std::runtime_error("Missing bundled DSP coefficient ROM (dsp_coef.bin)");
}

class DspMailbox {
public:
    ~DspMailbox() { ShutdownMixWorker(); }

    void Initialize() {
        JoinMix();
        RefreshMixMemoryMap();
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mixWorkerEnabled = RuntimeConfigFile::AudioMixWorkerEnabled(true);
        MarkDspInitialized();
        ResetDspTaskGlobals();
        m_mailState = MailState::WaitingForCmdListSize;
        m_cmdListSize = 0;
        m_toDspBusy = false;
        m_cpuMails.clear();
        m_deferredResumeCallbacks = 0;
        // Re-derived from the task's IRAM by ConfigureFromTask.
        m_ucodeCrc = 0;
        LoadResamplingCoefficients();
        PushMail(kDspInit);
    }

    void Stop() {
        JoinMix();
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mailState = MailState::WaitingForCmdListSize;
        m_cmdListSize = 0;
        m_toDspBusy = false;
        m_cpuMails.clear();
        m_lastCpuMail = 0;
        m_deferredResumeCallbacks = 0;
        m_ucodeCrc = 0;
    }

    void ConfigureFromTask(uint32_t taskPtr) {
        JoinMix();
        std::lock_guard<std::mutex> lock(m_mutex);
        ConfigureFromTaskLocked(taskPtr);
    }

    // Guest thread only, like every entry point below; the worker touches nothing but its job.
    bool MixBusy() const {
        std::lock_guard<std::mutex> lock(m_mixMutex);
        return m_mixPending || m_mixBusy;
    }

    void JoinMix() {
        std::unique_lock<std::mutex> lock(m_mixMutex);
        if (!m_mixPending && !m_mixBusy) {
            return;
        }
        PerfStats::WaitScope wait;
        m_mixIdle.wait(lock, [this] { return !m_mixPending && !m_mixBusy; });
    }

    void ShutdownMixWorker() {
        if (!m_mixThread.joinable()) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(m_mixMutex);
            m_mixStop = true;
        }
        m_mixWake.notify_all();
        m_mixThread.join();
    }

    void SetMixWorkerEnabled(bool enabled) {
        JoinMix();
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mixWorkerEnabled = enabled;
    }

    void SendMail(uint32_t mail) {
        std::lock_guard<std::mutex> lock(m_mutex);
        HandleMail(mail);
        m_toDspBusy = false;
    }

    void QueueResumeCallback() {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_deferredResumeCallbacks;
    }

    // DSPCancelTask (Dolphin SDK) only sets bit 1 (DSP_TASK_FLAG_CANCEL, value 2) in the task flags (+0x08); the DSP
    // then stops the task and mails DSP_DONE, and __DSPHandler calls the task's done callback (+0x30). The HLE never
    // mails DONE for a cancelled task, so deliver the done callback once from the deferred callback service (after
    // the canceller is waiting) and stop resuming. GOQEAF has no DSPCancelTask (dead-stripped, see audio.cpp), so this
    // only fires if guest code sets the flag itself.
    bool ServiceCancelledTask() {
        if (g_axTaskPtr == 0 || m_cancelDelivered) {
            return m_cancelDelivered;
        }
        uint32_t flags = 0;
        if (!Memory::TryRead32(g_axTaskPtr + 0x08u, flags) || (flags & 2u) == 0) {
            return false;
        }
        m_cancelDelivered = true;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_deferredResumeCallbacks = 0;
        }
        Memory::TryWrite32(g_axTaskPtr + 0x00u, 3);  // DSP_TASK_STATE_DONE
        InvokeAxTaskCallback(0x30u, true);
        return true;
    }

    void ServiceDeferredCallbacks() {
        if (ServiceCancelledTask()) {
            return;
        }
        while (true) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_deferredResumeCallbacks == 0) {
                    return;
                }
                --m_deferredResumeCallbacks;
            }
            InvokeAxTaskCallback(0x2cu, false);
        }
    }

    uint32_t CheckMailToDSP() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_toDspBusy ? 1u : 0u;
    }

    uint32_t CheckMailFromDSP() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_cpuMails.empty() ? 0u : 1u;
    }

    uint32_t ReadMailFromDSP() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_cpuMails.empty()) {
            return m_lastCpuMail & 0x7fffffffu;
        }
        m_lastCpuMail = m_cpuMails.front();
        m_cpuMails.pop_front();
        return m_lastCpuMail;
    }

private:
    void PushMail(uint32_t mail) {
        m_cpuMails.push_back(mail);
    }

    void HandleMail(uint32_t mail) {
        switch (m_mailState) {
        case MailState::WaitingForCmdListSize:
            if ((mail & kMailCmdListMask) == kMailCmdList) {
                m_cmdListSize = mail & 0xffffu;
                m_mailState = MailState::WaitingForCmdListAddress;
            } else if ((mail & 0xffff0000u) == kTaskMailToDsp) {
                HandleTaskMail(mail);
            }
            break;
        case MailState::WaitingForCmdListAddress:
            if (m_gcAx) {
                MixCommandList({mail, static_cast<uint16_t>(m_cmdListSize), m_ucodeCrc, BaseCoefficients()});
            } else {
                ReportUnmixedCommandList(mail);
            }
            m_cmdListSize = 0;
            // The DSP answers every command list with a yield; its resume callback is delivered after the AI DMA
            // callback (ServiceDeferredCallbacks).
            PushMail(kDspYield);
            ++m_deferredResumeCallbacks;
            m_mailState = MailState::WaitingForNextTask;
            break;
        case MailState::WaitingForNextTask:
            if ((mail & kMailCmdListMask) == kMailCmdList) {
                m_cmdListSize = mail & 0xffffu;
                m_mailState = MailState::WaitingForCmdListAddress;
            } else {
                HandleTaskMail(mail);
            }
            break;
        }
    }

    void HandleTaskMail(uint32_t mail) {
        switch (mail) {
        case kMailResume:
            PushMail(kDspResume);
            m_mailState = MailState::WaitingForCmdListSize;
            break;
        case kMailNewUCode:
        case kMailContinue:
            m_mailState = MailState::WaitingForCmdListSize;
            break;
        case kMailReset:
            PushMail(kDspDone);
            m_mailState = MailState::WaitingForCmdListSize;
            break;
        default:
            m_mailState = MailState::WaitingForCmdListSize;
            break;
        }
    }

    // A command list for a microcode this HLE does not mix (no GameCube AX task configured): nothing is mixed, the
    // mail protocol still answers so the sender does not wait forever.
    void ReportUnmixedCommandList(uint32_t addr) {
        if (m_loggedUnmixedCommandList.exchange(true, std::memory_order_relaxed)) {
            return;
        }
        RT_LOGF(RT_TAG_AUDIO, "AX: command list at 0x%08X for microcode 0x%08X is not a GameCube AX one; not mixed\n",
                addr, m_ucodeCrc);
        std::fflush(stderr);
    }

    // Four consecutive 0x200-halfword polyphase banks; the voice resample selects a bank (ax_gc.cpp).
    const int16_t* BaseCoefficients() const {
        return m_hasCoeffs ? m_coeffs.data() : nullptr;
    }

    void LoadResamplingCoefficients() {
        if (m_triedLoadCoeffs) {
            return;
        }
        m_triedLoadCoeffs = true;

        const auto path = FindDspCoefficientRom();
        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        if (!stream || stream.tellg() != static_cast<std::streamoff>(m_coeffs.size() * 2)) {
            throw std::runtime_error("Bundled DSP coefficient ROM has an invalid size: " +
                                     RuntimeConfigFile::PathToUtf8(path));
        }
        stream.seekg(0);
        std::array<uint8_t, kResamplingCoefficientCount * 2> bytes{};
        if (!stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
            throw std::runtime_error("Failed to read bundled DSP coefficient ROM: " +
                                     RuntimeConfigFile::PathToUtf8(path));
        }
        for (size_t i = 0; i < m_coeffs.size(); ++i) {
            const uint16_t word = static_cast<uint16_t>(bytes[i * 2]) << 8 |
                                  static_cast<uint16_t>(bytes[i * 2 + 1]);
            m_coeffs[i] = static_cast<int16_t>(word);
        }
        m_hasCoeffs = true;
    }

    void ConfigureFromTaskLocked(uint32_t taskPtr) {
        if (taskPtr == 0) {
            return;
        }

        const uint32_t iramAddr = ReadGuestU32OrZero(taskPtr + 0x0cu);
        const uint32_t iramLength = ReadGuestU32OrZero(taskPtr + 0x10u);
        const uint32_t crc = HashEctorGuest(iramAddr, iramLength);
        if (crc == 0) {
            return;
        }

        m_ucodeCrc = crc;
        const bool gcAx = IsGameCubeAxUCode(crc);
        if (gcAx != m_gcAx) {
            m_gcAx = gcAx;
            GcAxAttachAram(gcAx);
            GcAxReset();
            RT_LOGF(RT_TAG_AUDIO, "AX: microcode 0x%08X is %s\n", crc,
                    gcAx ? "GameCube AX" : "not a GameCube AX microcode");
        }
    }

    // One GameCube AX command list (ax_gc.cpp).
    struct MixJob {
        uint32_t address = 0;
        uint16_t sizeWords = 0;
        uint32_t ucodeCrc = 0;
        const int16_t* coeffs = nullptr;
    };

    void MixCommandList(const MixJob& job) {
        JoinMix();
        GcAxClassifyVoices();
        if (!m_mixWorkerEnabled || !EnsureMixWorker()) {
            GcAxRunCommandList(job.address, job.sizeWords, job.ucodeCrc, job.coeffs);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(m_mixMutex);
            m_mixJob = job;
            m_mixPending = true;
        }
        m_mixWake.notify_one();
    }

    bool EnsureMixWorker() {
        if (m_mixThread.joinable()) {
            return true;
        }
        if (m_mixWorkerFailed) {
            return false;
        }
        m_mixStop = false;
        try {
            m_mixThread = std::thread([this] { MixWorkerMain(); });
        } catch (const std::system_error&) {
            m_mixWorkerFailed = true;
            RT_LOGF(RT_TAG_AUDIO, "failed to start the mix worker; mixing on the game thread\n");
            return false;
        }
        RT_LOGF(RT_TAG_AUDIO, "AX: mixing on a worker thread\n");
        return true;
    }

    void MixWorkerMain() {
        for (;;) {
            MixJob job;
            {
                std::unique_lock<std::mutex> lock(m_mixMutex);
                m_mixWake.wait(lock, [this] { return m_mixStop || m_mixPending; });
                if (!m_mixPending) {
                    return;
                }
                job = m_mixJob;
                m_mixPending = false;
                m_mixBusy = true;
            }
            try {
                GcAxRunCommandList(job.address, job.sizeWords, job.ucodeCrc, job.coeffs);
            } catch (const std::exception& error) {
                ReportMixWorkerFailure(error.what());
            } catch (...) {
                ReportMixWorkerFailure("unknown exception");
            }
            {
                std::lock_guard<std::mutex> lock(m_mixMutex);
                m_mixBusy = false;
            }
            m_mixIdle.notify_all();
        }
    }

    void ReportMixWorkerFailure(const char* what) {
        if (m_loggedMixWorkerFailure.exchange(true, std::memory_order_relaxed)) {
            return;
        }
        RT_LOGF(RT_TAG_AUDIO, "the mix worker gave up on a command list: %s\n", what);
        std::fflush(stderr);
    }

    mutable std::mutex m_mutex;
    MailState m_mailState = MailState::WaitingForCmdListSize;
    bool m_toDspBusy = false;
    uint32_t m_cmdListSize = 0;
    std::deque<uint32_t> m_cpuMails;
    uint32_t m_lastCpuMail = 0;
    uint32_t m_deferredResumeCallbacks = 0;
    bool m_cancelDelivered = false;
    uint32_t m_ucodeCrc = 0;
    bool m_gcAx = false;  // the configured task runs a GameCube AX microcode (ax_gc.cpp)
    bool m_triedLoadCoeffs = false;
    bool m_hasCoeffs = false;
    std::array<int16_t, kResamplingCoefficientCount> m_coeffs{};
    std::atomic<bool> m_loggedUnmixedCommandList{false};

    std::thread m_mixThread;
    mutable std::mutex m_mixMutex;
    std::condition_variable m_mixWake;  // guest -> worker
    std::condition_variable m_mixIdle;  // worker -> guest
    MixJob m_mixJob;
    bool m_mixStop = false;
    bool m_mixPending = false;
    bool m_mixBusy = false;
    bool m_mixWorkerEnabled = false;
    bool m_mixWorkerFailed = false;
    std::atomic<bool> m_loggedMixWorkerFailure{false};
};

DspMailbox& Instance() {
    static DspMailbox dsp;
    return dsp;
}

} // namespace

void Init() {
    Instance().Initialize();
}

// No InitForAXOut: GOQEAF has no AX library (no __AXDSPTask to hand-build for __AXOutInitDSP); its DSP tasks reach
// the HLE through DSPAddTask 80209420 (salInitDsp 8024f384, __CARDUnlock 8020b530).

void Stop() {
    Instance().Stop();
}

uint32_t AddTask(uint32_t taskPtr) {
    if (taskPtr == 0) {
        return 0;
    }

    MarkDspInitialized();
    Instance().ConfigureFromTask(taskPtr);
    const uint32_t firstTask = ReadGuestU32OrZero(kDspFirstTaskAddr);
    if (firstTask == 0) {
        LinkSingleDspTask(taskPtr);
    } else {
        const uint32_t oldCurrent = ReadGuestU32OrZero(kDspCurrentTaskAddr);
        Memory::TryWrite32(oldCurrent + 0x38u, taskPtr);
        Memory::TryWrite32(taskPtr + 0x38u, 0);
        Memory::TryWrite32(taskPtr + 0x3cu, oldCurrent);
        Memory::TryWrite32(kDspCurrentTaskAddr, taskPtr);
    }
    Memory::TryWrite32(taskPtr + 0x00u, 0);
    Memory::TryWrite32(taskPtr + 0x08u, 1);
    if (taskPtr == ReadGuestU32OrZero(kDspFirstTaskAddr)) {
        AssertTask(taskPtr);
    }
    return taskPtr;
}

void SendMailToDSP(uint32_t mail) {
    Instance().SendMail(mail);
}

uint32_t CheckMailToDSP() {
    return Instance().CheckMailToDSP();
}

uint32_t CheckMailFromDSP() {
    return Instance().CheckMailFromDSP();
}

uint32_t ReadMailFromDSP() {
    return Instance().ReadMailFromDSP();
}

uint32_t AssertTask(uint32_t taskPtr) {
    if (taskPtr != 0) {
        g_axTaskPtr = taskPtr;
        Memory::TryWrite32(kDspAssertPendingAddr, 1);
        Memory::TryWrite32(kDspAssertTaskAddr, taskPtr);
        Memory::TryWrite32(kDspRunningTaskAddr, taskPtr);
        Memory::Write32(taskPtr, 1);
        Instance().QueueResumeCallback();
    }
    return taskPtr;
}

void ServiceDeferredCallbacks() {
    Instance().ServiceDeferredCallbacks();
}

void JoinMixWorker() {
    Instance().JoinMix();
}

bool MixWorkerBusy() {
    return Instance().MixBusy();
}

void ShutdownMixWorker() {
    Instance().ShutdownMixWorker();
}

void SetMixWorkerEnabled(bool enabled) {
    Instance().SetMixWorkerEnabled(enabled);
}



} // namespace AxDspHle
