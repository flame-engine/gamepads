#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct GamepadData {
  std::string id;
  std::string name;
  int vendor_id;
  int product_id;
};

struct Event {
  int time;
  std::string type;
  std::string key;
  double value;
};

// Gamepads seen through Windows.Gaming.Input, which ships with Windows 10 and
// later: nothing to install, unlike GameInput whose in-box v0 runtime does not
// deliver readings on some machines.
//
// One input thread tracks connections and polls the readings; the emitters are
// called from that thread. The other methods may be called from any thread.
class Gamepads {
 public:
  Gamepads();

  std::optional<
      std::function<void(const GamepadData& gamepad, const Event& event)>>
      event_emitter;
  std::optional<std::function<
      void(const std::string& id, const std::string& name, bool connected)>>
      connection_emitter;

  // Set the emitters first.
  void init();
  // Stops the input thread: no emitter is called once this returns.
  void stop();

  std::vector<GamepadData> get_gamepads();

  // True for every connected gamepad: Windows.Gaming.Input cannot tell
  // whether one has motors.
  bool has_rumble(const std::string& id);
  bool set_rumble(const std::string& id,
                  double low,
                  double high,
                  int milliseconds);

 private:
  struct State;

  void run();
  void rescan();
  void poll();

  std::unique_ptr<State> state_;
  std::mutex mutex_;  // guards `gamepads_` against get_gamepads()
  std::vector<GamepadData> gamepads_;
  std::atomic<bool> stopping_{false};
  std::atomic<bool> rescan_{true};
  std::thread thread_;
};

// Never destroyed: the plugin calls stop(), and if it does not, the input
// thread and the rumble worker must not be torn down by a static destructor,
// which runs under the loader lock.
extern Gamepads& gamepads;
