#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

#include "../rumble.h"

// A recording device: rumble.h runs unchanged, with its real deadline worker;
// no physical controller is needed.
struct Motors {
  std::mutex mutex;
  std::condition_variable changed;
  double low = 0;
  double high = 0;
  unsigned calls = 0;

  bool WaitForZero(unsigned minimum_calls) {
    std::unique_lock<std::mutex> lock(mutex);
    return changed.wait_for(lock, std::chrono::seconds(2), [&] {
      return calls >= minimum_calls && low == 0 && high == 0;
    });
  }
};

struct TestDevice {
  std::shared_ptr<Motors> motors;
  void Vibrate(double low, double high) {
    std::lock_guard<std::mutex> lock(motors->mutex);
    motors->low = low;
    motors->high = high;
    ++motors->calls;
    motors->changed.notify_all();
  }
};

int main() {
  auto motors = std::make_shared<Motors>();
  const std::string id = "gamepad";
  {
    RumbleScheduler<TestDevice> rumble;
    if (rumble.Has(id) || rumble.Set(id, 0.5, 0.5, 50))
      return 1;  // Unknown device.
    rumble.Add(id, TestDevice{motors});
    if (!rumble.Has(id) || !rumble.Set(id, 0.5, 0.5, 50))
      return 2;
    if (!motors->WaitForZero(2))
      return 3;  // Native expiry.
    if (!rumble.Set(id, 0.5, 0.5, 0) || !motors->WaitForZero(3))
      return 4;  // Zero duration.
    if (!rumble.Set(id, 0, 0, 30000) || !motors->WaitForZero(4))
      return 5;  // Explicit stop.
    if (rumble.Set(id, 1.5, 0.5, 100) || rumble.Set(id, 0.5, 0.5, 30001))
      return 6;  // Invalid parameters.
    if (!rumble.Set(id, 0.5, 0.5, 30000))
      return 7;
    rumble.Remove(id);
    if (!motors->WaitForZero(6) || rumble.Has(id))
      return 8;  // Disconnection stops the device.
    rumble.Add(id, TestDevice{motors});
    if (!rumble.Set(id, 0.5, 0.5, 30000))
      return 9;
  }
  if (!motors->WaitForZero(8))
    return 10;  // Destruction stops every device.
  return 0;
}
