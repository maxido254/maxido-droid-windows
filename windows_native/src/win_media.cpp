#include "atl/win_media.h"

#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <xaudio2.h>
#include <thread>
#include <Audioclient.h>
#include <Mmdeviceapi.h>
#include <ksmedia.h>
#include <combaseapi.h>
#include <mmreg.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <cmath>
#include <chrono>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "xaudio2.lib")

namespace atl::win {
namespace {
using Microsoft::WRL::ComPtr;

[[noreturn]] void throw_hresult(const char* operation, HRESULT hr) {
  throw std::runtime_error(std::string(operation) + " failed (HRESULT=" +
                           std::to_string(static_cast<unsigned long>(hr)) + ")");
}

}  // namespace

struct D3D11Surface::Impl {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  ComPtr<IDXGISwapChain> swap_chain;
  ComPtr<ID3D11RenderTargetView> render_target;
  HWND window = nullptr;
  std::uint32_t width = 0;
  std::uint32_t height = 0;

  void create_render_target() {
    ComPtr<ID3D11Texture2D> back_buffer;
    HRESULT hr = swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer));
    if (FAILED(hr)) throw_hresult("IDXGISwapChain::GetBuffer", hr);
    hr = device->CreateRenderTargetView(back_buffer.Get(), nullptr, &render_target);
    if (FAILED(hr)) throw_hresult("ID3D11Device::CreateRenderTargetView", hr);
  }
};

D3D11Surface::D3D11Surface() : impl_(std::make_unique<Impl>()) {}
D3D11Surface::~D3D11Surface() = default;
D3D11Surface::D3D11Surface(D3D11Surface&&) noexcept = default;
D3D11Surface& D3D11Surface::operator=(D3D11Surface&&) noexcept = default;

void D3D11Surface::initialize(HWND window, std::uint32_t width, std::uint32_t height, bool allow_warp) {
  if (window == nullptr || width == 0 || height == 0) throw std::invalid_argument("D3D11 surface requires a window and nonzero dimensions");
  if (impl_->device) throw std::logic_error("D3D11 surface is already initialized");

  DXGI_SWAP_CHAIN_DESC swap{};
  swap.BufferDesc.Width = width;
  swap.BufferDesc.Height = height;
  swap.BufferDesc.RefreshRate.Numerator = 60;
  swap.BufferDesc.RefreshRate.Denominator = 1;
  swap.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  swap.SampleDesc.Count = 1;
  swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  swap.BufferCount = 2;
  swap.OutputWindow = window;
  swap.Windowed = TRUE;
  swap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

  constexpr D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
  D3D_FEATURE_LEVEL obtained{};
  HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
      levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &swap,
      &impl_->swap_chain, &impl_->device, &obtained, &impl_->context);
  if (hr == E_INVALIDARG) {
    constexpr D3D_FEATURE_LEVEL fallback_levels[] = {D3D_FEATURE_LEVEL_11_0};
    hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        fallback_levels, 1, D3D11_SDK_VERSION, &swap, &impl_->swap_chain,
        &impl_->device, &obtained, &impl_->context);
  }
  if (FAILED(hr) && allow_warp) {
    impl_->swap_chain.Reset(); impl_->device.Reset(); impl_->context.Reset();
    constexpr D3D_FEATURE_LEVEL warp_levels[] = {D3D_FEATURE_LEVEL_11_0};
    hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
        warp_levels, 1, D3D11_SDK_VERSION, &swap, &impl_->swap_chain,
        &impl_->device, &obtained, &impl_->context);
  }
  if (FAILED(hr)) throw_hresult("D3D11CreateDeviceAndSwapChain", hr);
  impl_->window = window;
  impl_->width = width;
  impl_->height = height;
  impl_->create_render_target();
}

void D3D11Surface::resize(std::uint32_t width, std::uint32_t height) {
  if (!initialized()) throw std::logic_error("D3D11 surface is not initialized");
  if (width == 0 || height == 0) return; // minimized window
  impl_->context->OMSetRenderTargets(0, nullptr, nullptr);
  impl_->render_target.Reset();
  const HRESULT hr = impl_->swap_chain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
  if (FAILED(hr)) throw_hresult("IDXGISwapChain::ResizeBuffers", hr);
  impl_->width = width;
  impl_->height = height;
  impl_->create_render_target();
}

void D3D11Surface::clear(float red, float green, float blue, float alpha) {
  if (!initialized()) throw std::logic_error("D3D11 surface is not initialized");
  const float color[] = {red, green, blue, alpha};
  impl_->context->OMSetRenderTargets(1, impl_->render_target.GetAddressOf(), nullptr);
  impl_->context->ClearRenderTargetView(impl_->render_target.Get(), color);
}

void D3D11Surface::present(std::uint32_t sync_interval) {
  if (!initialized()) throw std::logic_error("D3D11 surface is not initialized");
  if (sync_interval > 4) throw std::invalid_argument("DXGI present sync interval must be between zero and four");
  const HRESULT hr = impl_->swap_chain->Present(sync_interval, 0);
  if (FAILED(hr)) throw_hresult("IDXGISwapChain::Present", hr);
}

bool D3D11Surface::initialized() const noexcept { return impl_ && impl_->device.Get() != nullptr && impl_->swap_chain.Get() != nullptr; }

struct XAudioPcmOutput::Impl final : IXAudio2VoiceCallback {
  struct AudioBlock { std::vector<std::int16_t> samples; };
  IXAudio2* engine = nullptr;
  IXAudio2MasteringVoice* mastering_voice = nullptr;
  IXAudio2SourceVoice* source_voice = nullptr;
  std::mutex buffer_mutex;
  std::vector<AudioBlock*> outstanding;
  std::atomic<long> device_error{0};
  std::uint16_t channels = 0;

  void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
  void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
  void STDMETHODCALLTYPE OnStreamEnd() override {}
  void STDMETHODCALLTYPE OnBufferStart(void*) override {}
  void STDMETHODCALLTYPE OnBufferEnd(void* context) override {
    auto* block = static_cast<AudioBlock*>(context);
    {
      std::lock_guard lock(buffer_mutex);
      const auto it = std::find(outstanding.begin(), outstanding.end(), block);
      if (it != outstanding.end()) outstanding.erase(it);
    }
    delete block;
  }
  void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
  void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT error) override {
    device_error.store(static_cast<long>(error), std::memory_order_relaxed);
  }

  void close() noexcept {
    if (source_voice != nullptr) {
      source_voice->Stop(0);
      source_voice->FlushSourceBuffers();
      source_voice->DestroyVoice();
      source_voice = nullptr;
    }
    {
      std::lock_guard lock(buffer_mutex);
      for (auto* block : outstanding) delete block;
      outstanding.clear();
    }
    if (mastering_voice != nullptr) { mastering_voice->DestroyVoice(); mastering_voice = nullptr; }
    if (engine != nullptr) { engine->Release(); engine = nullptr; }
    channels = 0;
  }
  ~Impl() { close(); }
};

XAudioPcmOutput::XAudioPcmOutput() : impl_(std::make_unique<Impl>()) {}
XAudioPcmOutput::~XAudioPcmOutput() = default;
XAudioPcmOutput::XAudioPcmOutput(XAudioPcmOutput&&) noexcept = default;
XAudioPcmOutput& XAudioPcmOutput::operator=(XAudioPcmOutput&&) noexcept = default;

void XAudioPcmOutput::open(std::uint32_t sample_rate, std::uint16_t channels) {
  if (sample_rate < 8000 || sample_rate > 192000 || (channels != 1 && channels != 2)) {
    throw std::invalid_argument("XAudio2 PCM output supports 8-192 kHz mono or stereo PCM16");
  }
  stop();
  impl_->device_error.store(0, std::memory_order_relaxed);
  HRESULT hr = XAudio2Create(&impl_->engine, 0, XAUDIO2_DEFAULT_PROCESSOR);
  if (FAILED(hr)) throw_hresult("XAudio2Create", hr);
  hr = impl_->engine->CreateMasteringVoice(&impl_->mastering_voice);
  if (FAILED(hr)) { impl_->close(); throw_hresult("CreateMasteringVoice", hr); }

  WAVEFORMATEX format{};
  format.wFormatTag = WAVE_FORMAT_PCM;
  format.nChannels = channels;
  format.nSamplesPerSec = sample_rate;
  format.wBitsPerSample = 16;
  format.nBlockAlign = static_cast<WORD>(channels * sizeof(std::int16_t));
  format.nAvgBytesPerSec = sample_rate * format.nBlockAlign;
  hr = impl_->engine->CreateSourceVoice(&impl_->source_voice, &format, 0,
      XAUDIO2_DEFAULT_FREQ_RATIO, impl_.get());
  if (FAILED(hr)) { impl_->close(); throw_hresult("CreateSourceVoice", hr); }
  hr = impl_->source_voice->Start(0);
  if (FAILED(hr)) { impl_->close(); throw_hresult("IXAudio2SourceVoice::Start", hr); }
  impl_->channels = channels;
}

void XAudioPcmOutput::submit(std::span<const std::int16_t> samples) {
  if (!opened()) throw std::logic_error("XAudio2 output is not open");
  if (samples.empty()) return;
  if (impl_->channels == 0 || samples.size() % impl_->channels != 0) {
    throw std::invalid_argument("PCM sample count must contain complete interleaved frames");
  }
  if (samples.size_bytes() > std::numeric_limits<UINT32>::max()) {
    throw std::length_error("PCM submission exceeds XAudio2 buffer size");
  }
  auto block = std::make_unique<Impl::AudioBlock>();
  block->samples.assign(samples.begin(), samples.end());
  XAUDIO2_BUFFER buffer{};
  buffer.AudioBytes = static_cast<UINT32>(block->samples.size() * sizeof(std::int16_t));
  buffer.pAudioData = reinterpret_cast<const BYTE*>(block->samples.data());
  buffer.pContext = block.get();
  auto* raw_block = block.get();
  {
    std::lock_guard lock(impl_->buffer_mutex);
    impl_->outstanding.push_back(raw_block);
  }
  (void)block.release(); // ownership transfers to OnBufferEnd/close before submission can callback.
  const HRESULT hr = impl_->source_voice->SubmitSourceBuffer(&buffer);
  if (FAILED(hr)) {
    bool caller_owns_block = false;
    {
      std::lock_guard lock(impl_->buffer_mutex);
      const auto it = std::find(impl_->outstanding.begin(), impl_->outstanding.end(), raw_block);
      if (it != impl_->outstanding.end()) {
        impl_->outstanding.erase(it);
        caller_owns_block = true;
      }
    }
    if (caller_owns_block) delete raw_block;
    throw_hresult("IXAudio2SourceVoice::SubmitSourceBuffer", hr);
  }
}

void XAudioPcmOutput::stop() noexcept { if (impl_) impl_->close(); }
bool XAudioPcmOutput::opened() const noexcept { return impl_ && impl_->source_voice != nullptr; }
long XAudioPcmOutput::last_device_error() const noexcept {
  return impl_ ? impl_->device_error.load(std::memory_order_relaxed) : 0;
}


struct WasapiPcmCapture::CaptureImpl {
  ComPtr<IMMDeviceEnumerator> enumerator;
  ComPtr<IMMDevice> device;
  ComPtr<IAudioClient> client;
  ComPtr<IAudioCaptureClient> capture;
  WAVEFORMATEX* format = nullptr;
  bool com_initialized = false;
  bool started = false;
  std::uint32_t rate = 0;
  std::uint16_t channel_count = 0;
  std::vector<float> pending_samples;
  std::size_t pending_offset = 0;
  std::atomic<long> device_error{0};

  ~CaptureImpl() { close(); }
  void close() noexcept {
    if (started && client) (void)client->Stop();
    started = false;
    capture.Reset(); client.Reset(); device.Reset(); enumerator.Reset();
    if (format) { CoTaskMemFree(format); format = nullptr; }
    if (com_initialized) { CoUninitialize(); com_initialized = false; }
    rate = 0; channel_count = 0; pending_samples.clear(); pending_offset = 0;
  }
};

WasapiPcmCapture::WasapiPcmCapture() : capture_(std::make_unique<CaptureImpl>()) {}
WasapiPcmCapture::~WasapiPcmCapture() = default;
WasapiPcmCapture::WasapiPcmCapture(WasapiPcmCapture&&) noexcept = default;
WasapiPcmCapture& WasapiPcmCapture::operator=(WasapiPcmCapture&&) noexcept = default;

void WasapiPcmCapture::open_default_input() {
  stop();
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (co == S_OK || co == S_FALSE) capture_->com_initialized = true;
  else if (co != RPC_E_CHANGED_MODE) throw_hresult("CoInitializeEx", co);
  HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
      IID_PPV_ARGS(&capture_->enumerator));
  if (FAILED(hr)) { capture_->close(); throw_hresult("CoCreateInstance(MMDeviceEnumerator)", hr); }
  hr = capture_->enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &capture_->device);
  if (FAILED(hr)) { capture_->close(); throw_hresult("GetDefaultAudioEndpoint(capture)", hr); }
  hr = capture_->device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
      reinterpret_cast<void**>(capture_->client.GetAddressOf()));
  if (FAILED(hr)) { capture_->close(); throw_hresult("Activate(IAudioClient)", hr); }
  hr = capture_->client->GetMixFormat(&capture_->format);
  if (FAILED(hr) || capture_->format == nullptr) { capture_->close(); throw_hresult("IAudioClient::GetMixFormat", FAILED(hr) ? hr : E_POINTER); }
  capture_->rate = capture_->format->nSamplesPerSec;
  capture_->channel_count = capture_->format->nChannels;
  if (capture_->rate < 8000 || capture_->rate > 384000 || capture_->channel_count == 0 || capture_->channel_count > 32) {
    capture_->close(); throw std::runtime_error("WASAPI endpoint mix format is outside supported limits");
  }
  // Shared mode lets Windows perform endpoint format conversion. The host
  // adapter converts the returned endpoint samples to normalized float PCM.
  hr = capture_->client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_NOPERSIST,
      10000000, 0, capture_->format, nullptr);
  if (FAILED(hr)) { capture_->close(); throw_hresult("IAudioClient::Initialize", hr); }
  hr = capture_->client->GetService(IID_PPV_ARGS(&capture_->capture));
  if (FAILED(hr)) { capture_->close(); throw_hresult("IAudioClient::GetService(IAudioCaptureClient)", hr); }
  hr = capture_->client->Start();
  if (FAILED(hr)) { capture_->close(); throw_hresult("IAudioClient::Start", hr); }
  capture_->started = true;
}

std::vector<float> WasapiPcmCapture::read_available(std::uint32_t max_frames) {
  if (!opened()) throw std::logic_error("WASAPI capture is not open");
  if (max_frames == 0 || max_frames > 1U * 1024U * 1024U) throw std::invalid_argument("WASAPI read frame limit is invalid");
  std::vector<float> output;
  output.reserve(static_cast<std::size_t>(max_frames) * capture_->channel_count);
  const auto channels = static_cast<std::size_t>(capture_->channel_count);
  auto drain_pending = [&] {
    if (capture_->pending_offset >= capture_->pending_samples.size()) {
      capture_->pending_samples.clear(); capture_->pending_offset = 0; return;
    }
    const auto frames_out = output.size() / channels;
    const auto frames_left = static_cast<std::size_t>(max_frames) - frames_out;
    const auto pending_left = (capture_->pending_samples.size() - capture_->pending_offset) / channels;
    const auto frames = std::min(frames_left, pending_left);
    const auto count = frames * channels;
    output.insert(output.end(), capture_->pending_samples.begin() + static_cast<std::ptrdiff_t>(capture_->pending_offset),
                  capture_->pending_samples.begin() + static_cast<std::ptrdiff_t>(capture_->pending_offset + count));
    capture_->pending_offset += count;
    if (capture_->pending_offset == capture_->pending_samples.size()) {
      capture_->pending_samples.clear(); capture_->pending_offset = 0;
    }
  };
  drain_pending();
  if (output.size() / channels >= max_frames) return output;

  const bool extensible = capture_->format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
      capture_->format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
  GUID subtype = GUID_NULL;
  if (extensible) subtype = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(capture_->format)->SubFormat;
  const bool is_float = capture_->format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
      (extensible && subtype == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
  const bool is_pcm = capture_->format->wFormatTag == WAVE_FORMAT_PCM ||
      (extensible && subtype == KSDATAFORMAT_SUBTYPE_PCM);
  if (!is_float && !is_pcm) throw std::runtime_error("WASAPI endpoint uses an unsupported sample subtype");
  const auto bits = capture_->format->wBitsPerSample;
  if ((is_float && bits != 32 && bits != 64) || (is_pcm && bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
    throw std::runtime_error("WASAPI endpoint sample bit depth is unsupported");
  }
  while (output.size() / channels < max_frames) {
    UINT32 packet_frames = 0;
    HRESULT hr = capture_->capture->GetNextPacketSize(&packet_frames);
    if (FAILED(hr)) { capture_->device_error.store(static_cast<long>(hr), std::memory_order_relaxed); throw_hresult("GetNextPacketSize", hr); }
    if (packet_frames == 0) break;
    BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
    hr = capture_->capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
    if (FAILED(hr)) { capture_->device_error.store(static_cast<long>(hr), std::memory_order_relaxed); throw_hresult("IAudioCaptureClient::GetBuffer", hr); }
    if (frames > 1U * 1024U * 1024U || static_cast<std::uint64_t>(frames) * channels >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max() / sizeof(float))) {
      (void)capture_->capture->ReleaseBuffer(frames);
      throw std::runtime_error("WASAPI capture packet exceeds configured bounds");
    }
    const auto sample_count = static_cast<std::size_t>(frames) * channels;
    capture_->pending_samples.clear();
    capture_->pending_offset = 0;
    capture_->pending_samples.reserve(sample_count);
    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) {
      capture_->pending_samples.insert(capture_->pending_samples.end(), sample_count, 0.0F);
    } else {
      const unsigned bytes_per_sample = bits / 8;
      for (std::size_t i = 0; i < sample_count; ++i) {
        const BYTE* sample = data + i * bytes_per_sample;
        float value = 0.0F;
        if (is_float && bits == 32) std::memcpy(&value, sample, sizeof(float));
        else if (is_float && bits == 64) { double v = 0; std::memcpy(&v, sample, sizeof(double)); value = static_cast<float>(v); }
        else if (bits == 8) value = (static_cast<int>(*sample) - 128) / 128.0F;
        else if (bits == 16) { std::int16_t v = 0; std::memcpy(&v, sample, sizeof(v)); value = static_cast<float>(v) / 32768.0F; }
        else if (bits == 24) {
          std::int32_t v = static_cast<std::int32_t>(sample[0]) | (static_cast<std::int32_t>(sample[1]) << 8) | (static_cast<std::int32_t>(sample[2]) << 16);
          if ((v & 0x800000) != 0) v |= static_cast<std::int32_t>(0xff000000U);
          value = static_cast<float>(v) / 8388608.0F;
        } else { std::int32_t v = 0; std::memcpy(&v, sample, sizeof(v)); value = static_cast<float>(static_cast<double>(v) / 2147483648.0); }
        capture_->pending_samples.push_back(std::clamp(value, -1.0F, 1.0F));
      }
    }
    // WASAPI capture packets must be released in full. Any unconsumed frames
    // remain in our bounded host buffer and are returned by the next call.
    hr = capture_->capture->ReleaseBuffer(frames);
    if (FAILED(hr)) { capture_->device_error.store(static_cast<long>(hr), std::memory_order_relaxed); throw_hresult("IAudioCaptureClient::ReleaseBuffer", hr); }
    drain_pending();
  }
  return output;
}
void WasapiPcmCapture::stop() noexcept { if (capture_) capture_->close(); }
bool WasapiPcmCapture::opened() const noexcept { return capture_ && capture_->started; }
std::uint32_t WasapiPcmCapture::sample_rate() const noexcept { return capture_ ? capture_->rate : 0; }
std::uint16_t WasapiPcmCapture::channels() const noexcept { return capture_ ? capture_->channel_count : 0; }
long WasapiPcmCapture::last_device_error() const noexcept { return capture_ ? capture_->device_error.load(std::memory_order_relaxed) : 0; }


struct XAudioQueuePump::PumpImpl {
  android::AudioOutputQueue& queue;
  std::atomic<bool> active{false};
  std::atomic<long> error{0};
  std::thread worker;
  explicit PumpImpl(android::AudioOutputQueue& q) : queue(q) {}
};
XAudioQueuePump::XAudioQueuePump(android::AudioOutputQueue& q) : pump_(std::make_unique<PumpImpl>(q)) {}
XAudioQueuePump::~XAudioQueuePump() { stop(); }
void XAudioQueuePump::start() {
  if (!pump_ || pump_->active.exchange(true)) throw std::logic_error("XAudio queue pump is already running");
  pump_->error.store(0, std::memory_order_relaxed);
  try {
    pump_->worker = std::thread([state=pump_.get()] {
      XAudioPcmOutput output;
      std::uint32_t rate = 0; std::uint16_t channels = 0;
      try {
        while (state->active.load(std::memory_order_relaxed)) {
          android::PcmBlock block;
          if (!state->queue.try_pop(block)) { std::this_thread::sleep_for(std::chrono::milliseconds(3)); continue; }
          if (!output.opened() || rate != block.sample_rate || channels != block.channels) {
            output.stop(); output.open(block.sample_rate, block.channels);
            rate = block.sample_rate; channels = block.channels;
          }
          output.submit(block.samples);
        }
      } catch (const std::exception&) {
        state->error.store(-1, std::memory_order_relaxed);
        state->active.store(false, std::memory_order_relaxed);
      }
      output.stop();
    });
  } catch (...) { pump_->active.store(false); throw; }
}
void XAudioQueuePump::stop() noexcept {
  if (!pump_) return;
  pump_->active.store(false, std::memory_order_relaxed);
  if (pump_->worker.joinable()) pump_->worker.join();
}
bool XAudioQueuePump::running() const noexcept { return pump_ && pump_->active.load(std::memory_order_relaxed); }
long XAudioQueuePump::last_error() const noexcept { return pump_ ? pump_->error.load(std::memory_order_relaxed) : 0; }

struct WasapiCapturePump::PumpImpl {
  android::AudioInputQueue& queue;
  std::atomic<bool> active{false};
  std::atomic<std::uint64_t> dropped{0};
  std::thread worker;
  mutable std::mutex error_mutex;
  std::string error;
  explicit PumpImpl(android::AudioInputQueue& q) : queue(q) {}
};
WasapiCapturePump::WasapiCapturePump(android::AudioInputQueue& q) : pump_(std::make_unique<PumpImpl>(q)) {}
WasapiCapturePump::~WasapiCapturePump() { stop(); }
void WasapiCapturePump::start() {
  if (!pump_ || pump_->active.exchange(true)) throw std::logic_error("WASAPI capture pump is already running");
  pump_->dropped.store(0); { std::lock_guard lock(pump_->error_mutex); pump_->error.clear(); }
  try {
    pump_->worker = std::thread([state=pump_.get()] {
      WasapiPcmCapture capture;
      try {
        capture.open_default_input();
        while (state->active.load(std::memory_order_relaxed)) {
          auto samples = capture.read_available(2048);
          if (!samples.empty() && !state->queue.push(capture.sample_rate(), capture.channels(), samples.data(), samples.size())) {
            state->dropped.fetch_add(1, std::memory_order_relaxed);
          }
          if (samples.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
      } catch (const std::exception& error) {
        std::lock_guard lock(state->error_mutex);
        state->error = error.what();
      }
      capture.stop();
      state->active.store(false, std::memory_order_relaxed);
    });
  } catch (...) { pump_->active.store(false); throw; }
}
void WasapiCapturePump::stop() noexcept {
  if (!pump_) return;
  pump_->active.store(false, std::memory_order_relaxed);
  if (pump_->worker.joinable()) pump_->worker.join();
}
bool WasapiCapturePump::running() const noexcept { return pump_ && pump_->active.load(std::memory_order_relaxed); }
std::uint64_t WasapiCapturePump::dropped_blocks() const noexcept { return pump_ ? pump_->dropped.load(std::memory_order_relaxed) : 0; }
std::string WasapiCapturePump::last_error() const {
  if (!pump_) return {};
  std::lock_guard lock(pump_->error_mutex); return pump_->error;
}

}  // namespace atl::win
