#pragma once

#include <chrono>
#include <cstdint>

// Freeze log: every presented frame that took longer than 100 ms is reported with where the time went
// (hle/opga/hitch_watch.cpp).
namespace OpgaHitch {

enum class Cost : uint32_t { GxWorker, FrameBegin, DiscRead, Count };

void Add(Cost cost, std::chrono::steady_clock::duration time) noexcept;
void AddAudioLost(int64_t micros) noexcept;  // audio time the poll cap dropped (hle/audio/audio.cpp)
void OnFramePresented() noexcept;            // game thread, once per present

void SetWaitingForGx(bool waiting) noexcept; // game thread, around a wait for the GX worker

class Scope {
public:
    explicit Scope(Cost cost) noexcept : m_cost(cost), m_start(std::chrono::steady_clock::now()) {
        if (cost == Cost::GxWorker) SetWaitingForGx(true);
    }
    ~Scope() {
        if (m_cost == Cost::GxWorker) SetWaitingForGx(false);
        Add(m_cost, std::chrono::steady_clock::now() - m_start);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Cost m_cost;
    std::chrono::steady_clock::time_point m_start;
};

} // namespace OpgaHitch
