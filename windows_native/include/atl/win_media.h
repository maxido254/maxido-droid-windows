#pragma once

#ifndef _WIN32
#error "Win32 media adapters are only available on Windows."
#endif

#include <Windows.h>
#include "atl/audio_service.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <vector>

namespace atl::win {

class D3D11Surface final {
 public:
  D3D11Surface();
  ~D3D11Surface();
  D3D11Surface(const D3D11Surface&) = delete;
  D3D11Surface& operator=(const D3D11Surface&) = delete;
  D3D11Surface(D3D11Surface&&) noexcept;
  D3D11Surface& operator=(D3D11Surface&&) noexcept;

  void initialize(HWND window, std::uint32_t width, std::uint32_t height, bool allow_warp = true);
  void resize(std::uint32_t width, std::uint32_t height);
  void clear(float red, float green, float blue, float alpha = 1.0F);
  void present(std::uint32_t sync_interval = 1);
  [[nodiscard]] bool initialized() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Native Windows PCM output using XAudio2. The input is interleaved signed
// 16-bit PCM. Buffer storage remains owned until XAudio2 signals completion.
class XAudioPcmOutput final {
 public:
  XAudioPcmOutput();
  ~XAudioPcmOutput();
  XAudioPcmOutput(const XAudioPcmOutput&) = delete;
  XAudioPcmOutput& operator=(const XAudioPcmOutput&) = delete;
  XAudioPcmOutput(XAudioPcmOutput&&) noexcept;
  XAudioPcmOutput& operator=(XAudioPcmOutput&&) noexcept;

  void open(std::uint32_t sample_rate, std::uint16_t channels);
  void submit(std::span<const std::int16_t> interleaved_samples);
  void stop() noexcept;
  [[nodiscard]] bool opened() const noexcept;
  [[nodiscard]] long last_device_error() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Windows shared-mode microphone/loopback capture using WASAPI. Returned
// samples are normalized interleaved float PCM in the endpoint mix format.
// This is a host AudioRecord input primitive, not Android AudioFlinger.
class WasapiPcmCapture final {
 public:
  WasapiPcmCapture();
  ~WasapiPcmCapture();
  WasapiPcmCapture(const WasapiPcmCapture&) = delete;
  WasapiPcmCapture& operator=(const WasapiPcmCapture&) = delete;
  WasapiPcmCapture(WasapiPcmCapture&&) noexcept;
  WasapiPcmCapture& operator=(WasapiPcmCapture&&) noexcept;
  void open_default_input();
  [[nodiscard]] std::vector<float> read_available(std::uint32_t max_frames = 8192);
  void stop() noexcept;
  [[nodiscard]] bool opened() const noexcept;
  [[nodiscard]] std::uint32_t sample_rate() const noexcept;
  [[nodiscard]] std::uint16_t channels() const noexcept;
  [[nodiscard]] long last_device_error() const noexcept;
 private:
  struct CaptureImpl;
  std::unique_ptr<CaptureImpl> capture_;
};

// Background bridge from the ART AudioTrack-style queue to XAudio2.
class XAudioQueuePump final {
 public:
  explicit XAudioQueuePump(android::AudioOutputQueue& queue);
  ~XAudioQueuePump();
  XAudioQueuePump(const XAudioQueuePump&) = delete;
  XAudioQueuePump& operator=(const XAudioQueuePump&) = delete;
  void start();
  void stop() noexcept;
  [[nodiscard]] bool running() const noexcept;
  [[nodiscard]] long last_error() const noexcept;
 private:
  struct PumpImpl;
  std::unique_ptr<PumpImpl> pump_;
};

// Background WASAPI capture -> bounded ART AudioRecord-style input queue.
class WasapiCapturePump final {
 public:
  explicit WasapiCapturePump(android::AudioInputQueue& queue);
  ~WasapiCapturePump();
  WasapiCapturePump(const WasapiCapturePump&) = delete;
  WasapiCapturePump& operator=(const WasapiCapturePump&) = delete;
  void start();
  void stop() noexcept;
  [[nodiscard]] bool running() const noexcept;
  [[nodiscard]] std::uint64_t dropped_blocks() const noexcept;
  [[nodiscard]] std::string last_error() const;
 private:
  struct PumpImpl;
  std::unique_ptr<PumpImpl> pump_;
};

}  // namespace atl::win
