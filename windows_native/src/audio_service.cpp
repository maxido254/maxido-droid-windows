#include "atl/audio_service.h"

#include <algorithm>
#include <limits>

namespace atl::android {


AudioInputQueue::AudioInputQueue(std::size_t max_queued_bytes)
    : max_queued_bytes_(max_queued_bytes) {
  if (max_queued_bytes_ < 4096 || max_queued_bytes_ > 256U * 1024U * 1024U) {
    throw AudioError("audio input queue capacity must be between 4 KiB and 256 MiB");
  }
}
bool AudioInputQueue::push(std::uint32_t rate, std::uint16_t channels,
                           const float* samples, std::size_t count) {
  if (rate < 8000 || rate > 384000 || channels == 0 || channels > 32 ||
      samples == nullptr || count == 0 || count % channels != 0) return false;
  if (count > max_queued_bytes_ / sizeof(float)) return false;
  PcmInputBlock block{rate, channels, std::vector<float>(samples, samples + count)};
  const auto bytes = block.samples.size() * sizeof(float);
  std::lock_guard lock(mutex_);
  if (bytes > max_queued_bytes_ - queued_bytes_) return false;
  blocks_.push_back(std::move(block)); queued_bytes_ += bytes; return true;
}
bool AudioInputQueue::peek(std::uint32_t& rate, std::uint16_t& channels, std::size_t& count) const {
  std::lock_guard lock(mutex_);
  if (blocks_.empty()) return false;
  rate = blocks_.front().sample_rate; channels = blocks_.front().channels;
  count = blocks_.front().samples.size(); return true;
}
bool AudioInputQueue::try_pop(PcmInputBlock& block) {
  std::lock_guard lock(mutex_);
  if (blocks_.empty()) return false;
  block = std::move(blocks_.front()); queued_bytes_ -= block.samples.size() * sizeof(float);
  blocks_.pop_front(); return true;
}
std::size_t AudioInputQueue::queued_bytes() const noexcept { std::lock_guard lock(mutex_); return queued_bytes_; }
void AudioInputQueue::clear() noexcept { std::lock_guard lock(mutex_); blocks_.clear(); queued_bytes_ = 0; }

AudioOutputQueue::AudioOutputQueue(std::size_t max_queued_bytes)
    : max_queued_bytes_(max_queued_bytes) {
  if (max_queued_bytes_ < 4096 || max_queued_bytes_ > 256U * 1024U * 1024U) {
    throw AudioError("audio queue capacity must be between 4 KiB and 256 MiB");
  }
}

void AudioOutputQueue::submit(std::uint32_t rate, std::uint16_t channels,
                              const std::int16_t* samples, std::size_t count) {
  if (rate < 8000 || rate > 192000 || (channels != 1 && channels != 2)) {
    throw AudioError("PCM output requires 8-192 kHz mono or stereo audio");
  }
  if (count == 0 || samples == nullptr || count % channels != 0) {
    throw AudioError("PCM block must contain complete, non-empty interleaved frames");
  }
  if (count > max_queued_bytes_ / sizeof(std::int16_t)) throw AudioError("PCM block exceeds audio queue capacity");
  PcmBlock block;
  block.sample_rate = rate;
  block.channels = channels;
  block.samples.assign(samples, samples + count);
  const auto bytes = block.samples.size() * sizeof(std::int16_t);
  std::lock_guard lock(mutex_);
  if (bytes > max_queued_bytes_ - queued_bytes_) throw AudioError("audio output queue is full");
  blocks_.push_back(std::move(block));
  queued_bytes_ += bytes;
}

bool AudioOutputQueue::try_pop(PcmBlock& block) {
  std::lock_guard lock(mutex_);
  if (blocks_.empty()) return false;
  block = std::move(blocks_.front());
  queued_bytes_ -= block.samples.size() * sizeof(std::int16_t);
  blocks_.pop_front();
  return true;
}
std::size_t AudioOutputQueue::queued_bytes() const noexcept {
  std::lock_guard lock(mutex_); return queued_bytes_;
}
void AudioOutputQueue::clear() noexcept {
  std::lock_guard lock(mutex_); blocks_.clear(); queued_bytes_ = 0;
}

}  // namespace atl::android
