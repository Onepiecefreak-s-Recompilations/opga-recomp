#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace aurora::gx {

// Decides how many pictures to insert between two game frames. The game's own rate comes first: when more than a few
// game frames in a window are late, one insertion level goes at once. It comes back only after a quiet time that doubles
// each time the level turns out to be too much again, so a GPU that cannot carry it is not asked every second.
// One producer thread; only request_reset may be called from another.
class InterpolationLoadControl {
public:
  static constexpr uint32_t WindowFrames = 60; // about one second
  static constexpr uint32_t ReduceMisses = 6;  // 6 late frames in a window: 54 game frames per second
  static constexpr uint32_t CleanMisses = 1;
  static constexpr uint32_t FirstQuietWindows = 5;
  static constexpr uint32_t MaxQuietWindows = 160;
  static constexpr uint32_t ProvenWindows = 60; // a level held this long resets the quiet time

  // Start over at the maximum with the next update, e.g. when the player picks a setting, even the same one.
  void request_reset() noexcept { m_resetRequested.store(true, std::memory_order_release); }

  void reset(uint32_t maximum) noexcept {
    m_maximum = maximum;
    m_target = maximum;
    m_quietWindows = 0;
    m_quietNeeded = FirstQuietWindows;
    m_restored = false;
    start_window();
  }

  // One game frame with the maximum in force now; returns the change of the target the load caused.
  int update(uint32_t maximum, bool paced) noexcept {
    if (m_resetRequested.exchange(false, std::memory_order_acq_rel) || maximum != m_maximum) {
      reset(maximum);
    }
    return report(paced);
  }

  uint32_t target() const noexcept { return m_target; }

  // Reports one game frame; returns the change of the target (-1, 0, +1).
  int report(bool paced) noexcept {
    ++m_frames;
    m_misses += paced ? 0 : 1;
    if (m_target > 0 && m_misses >= ReduceMisses) {
      --m_target;
      m_quietNeeded = m_restored ? std::min(m_quietNeeded * 2, MaxQuietWindows) : m_quietNeeded;
      m_restored = false;
      m_quietWindows = 0;
      start_window();
      return -1;
    }
    if (m_frames < WindowFrames) {
      return 0;
    }
    m_quietWindows = m_misses <= CleanMisses ? m_quietWindows + 1 : 0;
    start_window();
    if (m_target < m_maximum && m_quietWindows >= m_quietNeeded) {
      ++m_target;
      m_restored = true;
      m_quietWindows = 0;
      return 1;
    }
    if (m_restored && m_quietWindows >= ProvenWindows) {
      m_restored = false;
      m_quietNeeded = FirstQuietWindows;
    }
    return 0;
  }

private:
  void start_window() noexcept {
    m_frames = 0;
    m_misses = 0;
  }

  std::atomic_bool m_resetRequested{false};
  uint32_t m_maximum = 0;
  uint32_t m_target = 0;
  uint32_t m_frames = 0;
  uint32_t m_misses = 0;
  uint32_t m_quietWindows = 0;
  uint32_t m_quietNeeded = FirstQuietWindows;
  bool m_restored = false; // the current level was given back and has not proven itself yet
};

} // namespace aurora::gx
