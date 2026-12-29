#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace atl::android {

class AudioError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct PcmInputBlock {
  std::uint32_t sample_rate = 0;
  std::uint16_t channels = 0;
  std::vector<float> samples;
};

struct PcmBlock {
  std::uint32_t sample_rate = 0;
  std::uint16_t channels = 0;
  std::vector<std::int16_t> samples;
};

// Bounded host-side AudioTrack-style queue. A platform output pump (XAudio2
// on Windows) consumes blocks. This is not AudioFlinger or the full Android
// audio policy/route system.
class AudioInputQueue final {
 public:
  explicit AudioInputQueue(std::size_t max_queued_bytes = 8U * 1024U * 1024U);
  [[nodiscard]] bool push(std::uint32_t sample_rate, std::uint16_t channels,
                          const float* samples, std::size_t sample_count);
  [[nodiscard]] bool peek(std::uint32_t& sample_rate, std::uint16_t& channels,
                          std::size_t& sample_count) const;
  [[nodiscard]] bool try_pop(PcmInputBlock& block);
  [[nodiscard]] std::size_t queued_bytes() const noexcept;
  void clear() noexcept;
 private:
  const std::size_t max_queued_bytes_;
  mutable std::mutex mutex_;
  std::deque<PcmInputBlock> blocks_;
  std::size_t queued_bytes_ = 0;
};

class AudioOutputQueue final {
 public:
  explicit AudioOutputQueue(std::size_t max_queued_bytes = 8U * 1024U * 1024U);
  void submit(std::uint32_t sample_rate, std::uint16_t channels,
              const std::int16_t* samples, std::size_t sample_count);
  [[nodiscard]] bool try_pop(PcmBlock& block);
  [[nodiscard]] std::size_t queued_bytes() const noexcept;
  void clear() noexcept;
 private:
  const std::size_t max_queued_bytes_;
  mutable std::mutex mutex_;
  std::deque<PcmBlock> blocks_;
  std::size_t queued_bytes_ = 0;
};

}  // namespace atl::android
