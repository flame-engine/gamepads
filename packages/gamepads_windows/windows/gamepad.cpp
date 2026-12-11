#include "gamepad.h"

#include <winrt/Windows.Devices.Haptics.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Gaming.Input.h>

#include <chrono>
#include <ctime>
#include <iostream>
#include <list>

#include "pad_list.h"
#include "rumble.h"

using winrt::Windows::Foundation::IInspectable;
using winrt::Windows::Gaming::Input::Gamepad;
using winrt::Windows::Gaming::Input::GamepadReading;
using winrt::Windows::Gaming::Input::GamepadVibration;
using winrt::Windows::Gaming::Input::RawGameController;

Gamepads& gamepads = *new Gamepads();

namespace {

// Bits of GamepadButtons, the same as GameInputGamepadButtons: the key names
// are those of the previous GameInput backend.
std::string get_button_name(uint32_t button) {
  switch (button) {
    case 0x0001:
      return "menu";
    case 0x0002:
      return "view";
    case 0x0004:
      return "a";
    case 0x0008:
      return "b";
    case 0x0010:
      return "x";
    case 0x0020:
      return "y";
    case 0x0040:
      return "dpadUp";
    case 0x0080:
      return "dpadDown";
    case 0x0100:
      return "dpadLeft";
    case 0x0200:
      return "dpadRight";
    case 0x0400:
      return "leftShoulder";
    case 0x0800:
      return "rightShoulder";
    case 0x1000:
      return "leftThumbstick";
    case 0x2000:
      return "rightThumbstick";
  }
  return "button-" + std::to_string(button);
}

uint32_t buttons_of(const GamepadReading& reading) {
  return static_cast<uint32_t>(reading.Buttons);
}

std::list<Event> diff_states(const GamepadReading& old,
                             const GamepadReading& current) {
  const int time = static_cast<int>(std::time(nullptr));

  std::list<Event> events;
  if (old.LeftThumbstickX != current.LeftThumbstickX) {
    events.push_back(
        {time, "analog", "leftThumbstickX", current.LeftThumbstickX});
  }
  if (old.LeftThumbstickY != current.LeftThumbstickY) {
    events.push_back(
        {time, "analog", "leftThumbstickY", current.LeftThumbstickY});
  }
  if (old.RightThumbstickX != current.RightThumbstickX) {
    events.push_back(
        {time, "analog", "rightThumbstickX", current.RightThumbstickX});
  }
  if (old.RightThumbstickY != current.RightThumbstickY) {
    events.push_back(
        {time, "analog", "rightThumbstickY", current.RightThumbstickY});
  }
  if (old.LeftTrigger != current.LeftTrigger) {
    events.push_back({time, "analog", "leftTrigger", current.LeftTrigger});
  }
  if (old.RightTrigger != current.RightTrigger) {
    events.push_back({time, "analog", "rightTrigger", current.RightTrigger});
  }
  const uint32_t old_buttons = buttons_of(old);
  const uint32_t buttons = buttons_of(current);
  if (old_buttons != buttons) {
    // The 14 standard buttons; paddles are not reported.
    for (uint32_t i = 0; i < 14; ++i) {
      const uint32_t bit = 1u << i;
      if ((old_buttons & bit) != (buttons & bit)) {
        events.push_back(
            {time, "button", get_button_name(bit), buttons & bit ? 1.0 : 0.0});
      }
    }
  }
  return events;
}

struct Vibrator {
  Gamepad gamepad{nullptr};
  void Vibrate(double low, double high) {
    try {
      GamepadVibration vibration{};
      vibration.LeftMotor = low;
      vibration.RightMotor = high;
      gamepad.Vibration(vibration);
    } catch (...) {
    }
  }
};

// Whether Windows reports a rumble motor on the controller. An Xbox controller
// lists 2 over Bluetooth and 4 over USB (with the trigger motors).
bool has_rumble_motor(const RawGameController& raw) {
  // HID haptics waveform "Rumble": KnownSimpleHapticsControllerWaveforms only
  // names it in recent Windows SDKs.
  constexpr uint16_t rumble = 0x1005;
  try {
    for (const auto& haptics : raw.SimpleHapticsControllers()) {
      for (const auto& feedback : haptics.SupportedFeedback()) {
        if (feedback.Waveform() == rumble)
          return true;
      }
    }
  } catch (const winrt::hresult_error&) {
  }
  return false;
}

}  // namespace

struct Gamepads::State {
  struct Pad {
    GamepadData data;
    Gamepad gamepad{nullptr};
    RawGameController raw{nullptr};
    GamepadReading previous{};
  };
  std::vector<Pad> pads;  // input thread only
  // Between init() and stop(); the input thread adds and removes devices.
  std::unique_ptr<RumbleScheduler<Vibrator>> rumble;
};

Gamepads::Gamepads() : state_(std::make_unique<State>()) {}

void Gamepads::init() {
  if (thread_.joinable())
    return;
  stopping_ = false;
  rescan_ = true;
  state_->rumble = std::make_unique<RumbleScheduler<Vibrator>>();
  thread_ = std::thread([this] { run(); });
}

void Gamepads::stop() {
  if (!thread_.joinable())
    return;
  stopping_ = true;
  thread_.join();
  state_->rumble.reset();
}

std::vector<GamepadData> Gamepads::get_gamepads() {
  std::lock_guard<std::mutex> lock(mutex_);
  return gamepads_;
}

bool Gamepads::has_rumble(const std::string& id) {
  return state_->rumble && state_->rumble->Has(id);
}

bool Gamepads::set_rumble(const std::string& id,
                          double low,
                          double high,
                          int milliseconds) {
  return state_->rumble && state_->rumble->Set(id, low, high, milliseconds);
}

void Gamepads::run() {
  try {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
  } catch (const winrt::hresult_error& e) {
    std::cerr << "Gamepads: COM initialization failed: "
              << winrt::to_string(e.message()) << std::endl;
    return;
  }
  {
    // Connection events only trigger a rescan, made on this thread. The list
    // is also rescanned periodically: right after start-up it may still be
    // empty, and a gamepad may become available as a Gamepad after its
    // RawGameController.
    auto on_change = [this](const IInspectable&, const auto&) {
      rescan_ = true;
    };
    RawGameController::RawGameControllerAdded_revoker raw_added;
    RawGameController::RawGameControllerRemoved_revoker raw_removed;
    Gamepad::GamepadAdded_revoker added;
    Gamepad::GamepadRemoved_revoker removed;
    try {
      raw_added = RawGameController::RawGameControllerAdded(winrt::auto_revoke,
                                                            on_change);
      raw_removed = RawGameController::RawGameControllerRemoved(
          winrt::auto_revoke, on_change);
      added = Gamepad::GamepadAdded(winrt::auto_revoke, on_change);
      removed = Gamepad::GamepadRemoved(winrt::auto_revoke, on_change);
    } catch (const winrt::hresult_error& e) {
      std::cerr << "Gamepads: cannot watch connections: "
                << winrt::to_string(e.message()) << std::endl;
    }

    using Clock = std::chrono::steady_clock;
    auto next_scan = Clock::now();
    while (!stopping_) {
      const auto now = Clock::now();
      if (rescan_.exchange(false) || now >= next_scan) {
        rescan();
        next_scan = now + std::chrono::seconds(2);
      }
      poll();
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }

    // Stopping: no connection event, but no WinRT object outlives the
    // apartment of this thread.
    for (const auto& pad : state_->pads)
      state_->rumble->Remove(pad.data.id);
    state_->pads.clear();
    std::lock_guard<std::mutex> lock(mutex_);
    gamepads_.clear();
  }
  winrt::uninit_apartment();
}

void Gamepads::rescan() {
  std::vector<State::Pad> found;
  try {
    for (const auto& raw : RawGameController::RawGameControllers()) {
      const auto gamepad = Gamepad::FromGameController(raw);
      if (!gamepad)
        continue;  // not a standard (Xbox layout) gamepad
      found.push_back({{winrt::to_string(raw.NonRoamableId()),
                        winrt::to_string(raw.DisplayName()),
                        raw.HardwareVendorId(), raw.HardwareProductId()},
                       gamepad,
                       raw});
    }
  } catch (const winrt::hresult_error& e) {
    std::cerr << "Gamepads: cannot list controllers: "
              << winrt::to_string(e.message()) << std::endl;
    return;
  }

  UpdatePads(
      state_->pads, std::move(found),
      [this](const State::Pad& pad) {
        const GamepadData& data = pad.data;
        state_->rumble->Remove(data.id);
        {
          std::lock_guard<std::mutex> lock(mutex_);
          for (auto g = gamepads_.begin(); g != gamepads_.end(); ++g) {
            if (g->id == data.id) {
              gamepads_.erase(g);
              break;
            }
          }
        }
        std::cout << "Gamepad disconnected: " << data.id << std::endl;
        if (connection_emitter.has_value())
          (*connection_emitter)(data.id, data.name, false);
      },
      [this](const State::Pad& pad) {
        const GamepadData& data = pad.data;
        if (has_rumble_motor(pad.raw))
          state_->rumble->Add(data.id, Vibrator{pad.gamepad});
        {
          std::lock_guard<std::mutex> lock(mutex_);
          gamepads_.push_back(data);
        }
        std::cout << "Gamepad connected: " << data.id << " : " << data.name
                  << std::endl;
        if (connection_emitter.has_value())
          (*connection_emitter)(data.id, data.name, true);
      });
}

void Gamepads::poll() {
  for (auto& pad : state_->pads) {
    GamepadReading reading{};
    try {
      reading = pad.gamepad.GetCurrentReading();
    } catch (const winrt::hresult_error&) {
      continue;  // disconnected: the next rescan removes it
    }
    const auto events = diff_states(pad.previous, reading);
    pad.previous = reading;
    if (!event_emitter.has_value())
      continue;
    for (const auto& event : events)
      (*event_emitter)(pad.data, event);
  }
}
