#include <string>
#include <vector>

#include "../pad_list.h"

// `gamepad` stands for the Gamepad object: a new number is a new object.
struct Pad {
  struct {
    std::string id;
  } data;
  int gamepad = 0;
  int previous = 0;  // the last reading, reset when the pad is added
};

struct Log {
  std::vector<std::string> events;
};

static std::vector<std::string> Update(std::vector<Pad>& pads,
                                       std::vector<Pad> found) {
  Log log;
  UpdatePads(
      pads, std::move(found),
      [&](const Pad& pad) { log.events.push_back("-" + pad.data.id); },
      [&](const Pad& pad) { log.events.push_back("+" + pad.data.id); });
  return log.events;
}

int main() {
  using Events = std::vector<std::string>;
  std::vector<Pad> pads;

  if (Update(pads, {{{"a"}, 1}}) != Events{"+a"})
    return 1;             // Connection.
  pads[0].previous = 42;  // a button held
  if (Update(pads, {{{"a"}, 1}}) != Events{})
    return 2;  // Same object: nothing to report.
  if (pads.size() != 1 || pads[0].previous != 42)
    return 3;  // ...and its last reading is kept.

  // Unplugged and plugged back between two scans: same id, new object.
  if (Update(pads, {{{"a"}, 2}}) != (Events{"-a", "+a"}))
    return 4;
  if (pads.size() != 1 || pads[0].gamepad != 2)
    return 5;  // The new object is polled...
  if (pads[0].previous != 0)
    return 6;  // ...from a fresh reading.

  if (Update(pads, {{{"a"}, 2}, {{"b"}, 3}}) != Events{"+b"})
    return 7;  // A second pad.
  if (Update(pads, {{{"b"}, 3}}) != Events{"-a"})
    return 8;  // Disconnection.
  if (pads.size() != 1 || pads[0].data.id != "b")
    return 9;
  if (Update(pads, {}) != Events{"-b"} || !pads.empty())
    return 10;
  return 0;
}
