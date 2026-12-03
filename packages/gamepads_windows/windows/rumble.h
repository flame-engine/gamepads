#pragma once

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

// Rumble effects of the connected gamepads, each with a native expiry.
//
// `Device` is a copyable handle with `void Vibrate(double low, double high)`;
// it must not throw. Devices are added and removed by the input thread and
// driven from the platform thread: every call to a device is made under the
// lock. No detached work outlives this object, and every device is stopped
// when it is removed or when this object is destroyed.
template <typename Device>
class RumbleScheduler {
 public:
  RumbleScheduler() : worker_([this] { Expire(); }) {}

  ~RumbleScheduler() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    changed_.notify_all();
    worker_.join();
    for (auto& item : devices_)
      item.second.device.Vibrate(0, 0);
  }

  RumbleScheduler(const RumbleScheduler&) = delete;
  RumbleScheduler& operator=(const RumbleScheduler&) = delete;

  void Add(const std::string& id, Device device) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = devices_.find(id);
    if (it != devices_.end()) {
      it->second.device.Vibrate(0, 0);
      devices_.erase(it);
    }
    devices_.emplace(id, Entry{std::move(device)});
    changed_.notify_all();
  }

  void Remove(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = devices_.find(id);
    if (it == devices_.end())
      return;
    it->second.device.Vibrate(0, 0);
    devices_.erase(it);
    changed_.notify_all();
  }

  bool Has(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    return devices_.count(id) != 0;
  }

  bool Set(const std::string& id, double low, double high, int milliseconds) {
    if (!(low >= 0 && low <= 1 && high >= 0 && high <= 1) || milliseconds < 0 ||
        milliseconds > 30000)
      return false;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = devices_.find(id);
    if (it == devices_.end())
      return false;
    auto& entry = it->second;
    const bool stop = milliseconds == 0 || (low == 0 && high == 0);
    if (stop)
      entry.device.Vibrate(0, 0);
    else
      entry.device.Vibrate(low, high);
    entry.active = !stop;
    entry.until = Clock::now() + std::chrono::milliseconds(milliseconds);
    changed_.notify_all();
    return true;
  }

 private:
  using Clock = std::chrono::steady_clock;
  struct Entry {
    Device device;
    bool active = false;
    Clock::time_point until{};
  };

  void Expire() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
      auto next = (Clock::time_point::max)();
      for (auto& item : devices_) {
        auto& entry = item.second;
        if (!entry.active)
          continue;
        if (entry.until <= Clock::now()) {
          entry.device.Vibrate(0, 0);
          entry.active = false;
        } else if (entry.until < next) {
          next = entry.until;
        }
      }
      if (next == (Clock::time_point::max)())
        changed_.wait(lock);
      else
        changed_.wait_until(lock, next);
    }
  }

  std::mutex mutex_;
  std::condition_variable changed_;
  std::map<std::string, Entry> devices_;
  bool stopping_ = false;
  std::thread worker_;  // last: started once the members above exist
};
