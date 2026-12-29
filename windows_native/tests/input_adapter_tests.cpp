#include "atl/input_adapter.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
void require(bool condition, const char* message) {
  if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
}

int main() {
  require(atl::input::android_keycode_from_virtual_key('A').value_or(-1) == 29, "A key mapping");
  require(atl::input::android_keycode_from_virtual_key('Z').value_or(-1) == 54, "Z key mapping");
  require(atl::input::android_keycode_from_virtual_key('0').value_or(-1) == 7, "0 key mapping");
  require(atl::input::android_keycode_from_virtual_key(0x25).value_or(-1) == 21, "left arrow mapping");
  require(!atl::input::android_keycode_from_virtual_key(0xFF).has_value(), "unknown key remains unmapped");
  const auto key = atl::input::translate_key('C', true, 2, true, false, false);
  require(key.action == atl::input::Action::down && key.android_keycode == 31 && key.repeat_count == 2,
          "keyboard action and repeat count");
  require((key.meta_state & 1U) != 0, "shift modifier translation");
  const auto touch = atl::input::translate_pointer(atl::input::Action::down,
      atl::input::Source::touch, 123.0F, 456.0F, 3);
  require(touch.pointer_id == 3 && touch.x == 123.0F && touch.y == 456.0F, "touch pointer translation");
  bool rejected = false;
  try { (void)atl::input::translate_pointer(atl::input::Action::move, atl::input::Source::keyboard, 1, 2); }
  catch (...) { rejected = true; }
  require(rejected, "keyboard cannot be used as pointer source");
  rejected = false;
  try { (void)atl::input::translate_pointer(atl::input::Action::move, atl::input::Source::mouse, NAN, 2); }
  catch (...) { rejected = true; }
  require(rejected, "non-finite pointer position rejected");
  atl::input::EventQueue queue(1);
  require(queue.push(key), "input event queued");
  require(!queue.push(touch), "bounded queue reports overflow");
  require(queue.size() == 1, "input queue size");
  atl::input::Event queued;
  require(queue.try_pop(queued) && queued.android_keycode == key.android_keycode, "input queue preserves event");
  require(!queue.try_pop(queued), "empty input queue reports no event");
  std::puts("PASS: Android key, modifier, mouse/touch input event translation and queue");
  return 0;
}
