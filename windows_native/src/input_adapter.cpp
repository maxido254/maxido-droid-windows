#include "atl/input_adapter.h"

#include <cmath>
#include <stdexcept>

namespace atl::input {
namespace {
constexpr std::uint32_t kVkBack = 0x08;
constexpr std::uint32_t kVkTab = 0x09;
constexpr std::uint32_t kVkReturn = 0x0D;
constexpr std::uint32_t kVkShift = 0x10;
constexpr std::uint32_t kVkControl = 0x11;
constexpr std::uint32_t kVkAlt = 0x12;
constexpr std::uint32_t kVkEscape = 0x1B;
constexpr std::uint32_t kVkSpace = 0x20;
constexpr std::uint32_t kVkPrior = 0x21;
constexpr std::uint32_t kVkNext = 0x22;
constexpr std::uint32_t kVkEnd = 0x23;
constexpr std::uint32_t kVkHome = 0x24;
constexpr std::uint32_t kVkLeft = 0x25;
constexpr std::uint32_t kVkUp = 0x26;
constexpr std::uint32_t kVkRight = 0x27;
constexpr std::uint32_t kVkDown = 0x28;
constexpr std::uint32_t kVkDelete = 0x2E;
constexpr std::uint32_t kVk0 = 0x30;
constexpr std::uint32_t kVk9 = 0x39;
constexpr std::uint32_t kVkA = 0x41;
constexpr std::uint32_t kVkZ = 0x5A;
constexpr std::uint32_t kVkNumpad0 = 0x60;
constexpr std::uint32_t kVkNumpad9 = 0x69;
constexpr std::uint32_t kVkF1 = 0x70;
constexpr std::uint32_t kVkF12 = 0x7B;

constexpr std::uint32_t kMetaShift = 0x1;
constexpr std::uint32_t kMetaAlt = 0x2;
constexpr std::uint32_t kMetaControl = 0x1000;
}  // namespace

std::optional<std::int32_t> android_keycode_from_virtual_key(std::uint32_t vk) noexcept {
  if (vk >= kVkA && vk <= kVkZ) return 29 + static_cast<std::int32_t>(vk - kVkA);
  if (vk >= kVk0 && vk <= kVk9) {
    constexpr std::int32_t digit_codes[] = {7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    return digit_codes[vk - kVk0];
  }
  if (vk >= kVkNumpad0 && vk <= kVkNumpad9) return 144 + static_cast<std::int32_t>(vk - kVkNumpad0);
  if (vk >= kVkF1 && vk <= kVkF12) return 131 + static_cast<std::int32_t>(vk - kVkF1);
  switch (vk) {
    case kVkBack: return 67;       // KEYCODE_DEL
    case kVkTab: return 61;
    case kVkReturn: return 66;
    case kVkEscape: return 111;
    case kVkSpace: return 62;
    case kVkPrior: return 92;      // PAGE_UP
    case kVkNext: return 93;       // PAGE_DOWN
    case kVkEnd: return 123;
    case kVkHome: return 122;
    case kVkLeft: return 21;
    case kVkUp: return 19;
    case kVkRight: return 22;
    case kVkDown: return 20;
    case kVkDelete: return 112;
    case kVkShift: return 59;
    case kVkControl: return 113;
    case kVkAlt: return 57;
    default: return std::nullopt;
  }
}

Event translate_key(std::uint32_t vk, bool pressed, std::uint32_t repeat_count,
                    bool shift, bool control, bool alt) {
  const auto key = android_keycode_from_virtual_key(vk);
  if (!key) throw std::invalid_argument("unsupported Win32 virtual key has no Android keycode mapping");
  Event event;
  event.action = pressed ? Action::down : Action::up;
  event.source = Source::keyboard;
  event.android_keycode = *key;
  event.repeat_count = repeat_count;
  if (shift) event.meta_state |= kMetaShift;
  if (alt) event.meta_state |= kMetaAlt;
  if (control) event.meta_state |= kMetaControl;
  return event;
}

Event translate_pointer(Action action, Source source, float x, float y, std::uint32_t pointer_id) {
  if (source == Source::keyboard) throw std::invalid_argument("pointer event source cannot be keyboard");
  if (!std::isfinite(x) || !std::isfinite(y)) throw std::invalid_argument("pointer coordinates must be finite and non-negative");
  Event event;
  event.action = action;
  event.source = source;
  event.pointer_id = pointer_id;
  event.x = x;
  event.y = y;
  return event;
}

EventQueue::EventQueue(std::size_t capacity) : capacity_(capacity) {
  if (capacity == 0) throw std::invalid_argument("input event queue capacity must be nonzero");
}

bool EventQueue::push(const Event& event) {
  std::lock_guard lock(mutex_);
  if (events_.size() >= capacity_) return false;
  events_.push_back(event);
  return true;
}

bool EventQueue::try_pop(Event& event) {
  std::lock_guard lock(mutex_);
  if (events_.empty()) return false;
  event = events_.front();
  events_.pop_front();
  return true;
}

std::size_t EventQueue::size() const {
  std::lock_guard lock(mutex_);
  return events_.size();
}

void EventQueue::clear() {
  std::lock_guard lock(mutex_);
  events_.clear();
}

}  // namespace atl::input
