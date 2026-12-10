#pragma once

#include <utility>
#include <vector>

// Brings `pads` in line with `found`, the pads listed by the latest scan.
//
// `Pad` has `data.id` and a `gamepad` handle comparable with ==. A pad whose
// id is still listed but whose handle changed was unplugged and plugged back
// between two scans: it is removed, then added again. `on_removed` gets each
// removed pad, `on_added` each added one, once it is in `pads`.
template <typename Pad, typename Removed, typename Added>
void UpdatePads(std::vector<Pad>& pads,
                std::vector<Pad> found,
                Removed on_removed,
                Added on_added) {
  const auto listed = [](const std::vector<Pad>& list, const Pad& wanted,
                         bool same_handle) {
    for (const auto& pad : list) {
      if (pad.data.id == wanted.data.id &&
          (!same_handle || pad.gamepad == wanted.gamepad))
        return true;
    }
    return false;
  };

  for (auto it = pads.begin(); it != pads.end();) {
    if (listed(found, *it, true)) {
      ++it;
      continue;
    }
    const Pad removed = std::move(*it);
    it = pads.erase(it);
    on_removed(removed);
  }

  for (auto& pad : found) {
    if (listed(pads, pad, false))
      continue;
    pads.push_back(std::move(pad));
    on_added(pads.back());
  }
}
