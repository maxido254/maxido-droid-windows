#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>

namespace atl::input {

enum class Action { down, up, move, cancel };
enum class Source { keyboard, mouse, touch };

struct Event {
  Action action = Action::move;
  Source source = Source::touch;
  std::int32_t android_keycode = 0;
  std::uint32_t pointer_id = 0;
  float x = 0.0F;
  float y = 0.0F;
  std::uint32_t meta_state = 0;
  std::uint32_t repeat_count = 0;
};

// Maps Win32 virtual-key values to Android KeyEvent key codes. Unknown keys
// return nullopt; they are never silently mapped to an unrelated key.
[[nodiscard]] std::optional<std::int32_t> android_keycode_from_virtual_key(std::uint32_t vk) noexcept;
[[nodiscard]] Event translate_key(std::uint32_t vk, bool pressed,
                                  std::uint32_t repeat_count = 0,
                                  bool shift = false, bool control = false,
                                  bool alt = false);
[[nodiscard]] Event translate_pointer(Action action, Source source,
                                      float x, float y,
                                      std::uint32_t pointer_id = 0);

// Bounded queue between the Win32 message loop and a future Android input
// dispatcher. push() returns false rather than silently overwriting events.
class EventQueue final {
 public:
  explicit EventQueue(std::size_t capacity = 4096);
  [[nodiscard]] bool push(const Event& event);
  [[nodiscard]] bool try_pop(Event& event);
  [[nodiscard]] std::size_t size() const;
  void clear();
 private:
  const std::size_t capacity_;
  mutable std::mutex mutex_;
  std::deque<Event> events_;
};

}  // namespace atl::input
