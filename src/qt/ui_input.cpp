#include "ui_input.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string_view>

namespace m2::qt {
namespace {
using namespace frontend;

constexpr std::array buttons{
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
    SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_GUIDE};
constexpr std::array button_names{
    "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "South", "East", "West", "LeftShoulder",
    "RightShoulder", "Start", "Back", "North", "LeftStick", "RightStick", "Guide"};
constexpr std::array mouse_masks{SDL_BUTTON_LMASK, SDL_BUTTON_MMASK, SDL_BUTTON_RMASK, SDL_BUTTON_X1MASK, SDL_BUTTON_X2MASK};
constexpr std::array hat_directions{SDL_HAT_UP, SDL_HAT_RIGHT, SDL_HAT_DOWN, SDL_HAT_LEFT};
constexpr std::array hat_names{"Up", "Right", "Down", "Left"};

SDL_GamepadButton GamepadButton(const std::string& name) {
    const auto it = std::find(button_names.begin(), button_names.end(), name);
    if (it != button_names.end()) return buttons[static_cast<std::size_t>(it - button_names.begin())];
    return SDL_GetGamepadButtonFromString(name.c_str());
}

bool KeyHeld(const bool* keys, const std::string& name) {
    if (!keys || name.empty()) return false;
    const auto code = SDL_GetScancodeFromName(name.c_str());
    return code != SDL_SCANCODE_UNKNOWN && keys[code];
}

int ReadIndex(std::string_view value) {
    int index = -1;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), index);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() ? index : -1;
}

bool ControllerHeld(const Controller* device, const std::string& source) {
    if (!device || source.empty()) return false;
    if (source.starts_with("Button ")) {
        const auto index = ReadIndex(std::string_view(source).substr(7));
        return index >= 0 && index < SDL_GetNumJoystickButtons(device->joystick) &&
            SDL_GetJoystickButton(device->joystick, index);
    }
    if (source.starts_with("Hat ")) {
        const auto token = source.find(' ', 4);
        if (token == std::string::npos) return false;
        const auto index = ReadIndex(std::string_view(source).substr(4, token - 4));
        for (std::size_t i = 0; i < hat_names.size(); ++i)
            if (source.compare(token + 1, std::string::npos, hat_names[i]) == 0)
                return index >= 0 && index < SDL_GetNumJoystickHats(device->joystick) &&
                    (SDL_GetJoystickHat(device->joystick, index) & hat_directions[i]) != 0;
        return false;
    }
    if (const auto axis = ReadControllerAxis(source, device)) return *axis > 0.49f;
    const auto button = GamepadButton(source);
    return device->gamepad && button != SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(device->gamepad, button);
}

SDL_JoystickID Instance(const Controller& device) { return SDL_GetJoystickID(device.joystick); }

}

std::optional<float> ReadControllerAxis(const std::string& source, const Controller* device) {
    if (!device) return {};
    Sint16 value;
    std::size_t sign;
    if (source.starts_with("Axis:") && source.size() > 6 && device->gamepad) {
        sign = 5;
        const auto axis = SDL_GetGamepadAxisFromString(source.c_str() + sign + 1);
        if (axis == SDL_GAMEPAD_AXIS_INVALID) return {};
        value = SDL_GetGamepadAxis(device->gamepad, axis);
    } else if (source.starts_with("Raw axis:") && source.size() > 10) {
        sign = 9;
        const int axis = ReadIndex(std::string_view(source).substr(sign + 1));
        if (axis < 0 || axis >= SDL_GetNumJoystickAxes(device->joystick)) return {};
        value = SDL_GetJoystickAxis(device->joystick, axis);
    } else {
        return {};
    }
    const float normalized = static_cast<float>(value) / (value < 0 ? 32768.0f : 32767.0f);
    return source[sign] == '-' ? -normalized : normalized;
}

bool BindingHeld(const frontend::InputBinding& binding, const bool* keys, const Controller* device, Uint32 mouse_buttons) {
    const auto mouse = std::find(MouseButtonNames.begin(), MouseButtonNames.end(), binding.mouse);
    return KeyHeld(keys, binding.key) || KeyHeld(keys, binding.alternate_key) ||
        ControllerHeld(device, binding.gamepad_button) || ControllerHeld(device, binding.alternate_controller) ||
        (mouse != MouseButtonNames.end() && (mouse_buttons & mouse_masks[static_cast<std::size_t>(mouse - MouseButtonNames.begin())]));
}

void InputManager::AddController(SDL_JoystickID id) {
    if (std::any_of(devices_.begin(), devices_.end(), [id](const Controller& item) { return Instance(item) == id; })) return;
    auto* gamepad = SDL_IsGamepad(id) ? SDL_OpenGamepad(id) : nullptr;
    auto* joystick = gamepad ? SDL_GetGamepadJoystick(gamepad) : SDL_OpenJoystick(id);
    if (!joystick) return;
    char guid[33]{};
    SDL_GUIDToString(SDL_GetJoystickGUID(joystick), guid, sizeof(guid));
    std::string identity = guid;
    if (const auto* serial = SDL_GetJoystickSerial(joystick); serial && *serial) identity += "/serial/" + std::string(serial);
    else if (const auto* path = SDL_GetJoystickPath(joystick); path && *path) identity += "/path/" + std::string(path);
    const auto* name = gamepad ? SDL_GetGamepadName(gamepad) : SDL_GetJoystickName(joystick);
    devices_.push_back({joystick, gamepad, std::move(identity), name ? name : "Controller"});
    ++device_revision_;
}

void InputManager::RemoveController(SDL_JoystickID id) {
    const auto it = std::find_if(devices_.begin(), devices_.end(), [id](const Controller& item) { return Instance(item) == id; });
    if (it == devices_.end()) return;
    if (it->gamepad) SDL_CloseGamepad(it->gamepad);
    else SDL_CloseJoystick(it->joystick);
    devices_.erase(it);
    ++device_revision_;
}

void InputManager::CloseControllers() {
    while (!devices_.empty()) RemoveController(Instance(devices_.back()));
}

void InputManager::AssignControllers(const frontend::ControllerAssignments& saved) {
    ports_.fill(0);
    const auto used = [&](SDL_JoystickID id) { return std::find(ports_.begin(), ports_.end(), id) != ports_.end(); };
    for (std::size_t i = 0; i < ports_.size(); ++i) {
        if (saved[i].empty() || saved[i] == "none") continue;
        const auto matches = [&](const Controller& item) { return item.identity == saved[i]; };
        // A model without a unique serial or path can be restored when one matching device is present.
        if (std::count_if(devices_.begin(), devices_.end(), matches) != 1) continue;
        const auto device = std::find_if(devices_.begin(), devices_.end(), matches);
        if (!used(Instance(*device))) ports_[i] = Instance(*device);
    }
    for (std::size_t i = 0; i < ports_.size(); ++i) {
        if (!saved[i].empty()) continue;
        const auto device = std::find_if(devices_.begin(), devices_.end(), [&](const Controller& item) {
            return !used(Instance(item)) && std::find(saved.begin(), saved.end(), item.identity) == saved.end();
        });
        if (device != devices_.end()) ports_[i] = Instance(*device);
    }
}

const Controller* InputManager::Pad(unsigned port) const {
    const auto it = std::find_if(devices_.begin(), devices_.end(),
        [&](const Controller& device) { return Instance(device) == ports_[port]; });
    return it == devices_.end() ? nullptr : &*it;
}

void InputManager::BeginCapture(BindingCell cell, CaptureKind kind, bool append) {
    capture_ = cell;
    capture_kind_ = kind;
    append_ = append;
    axis_start_.clear();
    if (kind == CaptureKind::Keyboard) return;
    for (const auto& device : devices_) {
        AxisStart axes{Instance(device), {}};
        const int count = device.gamepad ? SDL_GAMEPAD_AXIS_COUNT : SDL_GetNumJoystickAxes(device.joystick);
        for (int i = 0; i < count; ++i) {
            axes.values.push_back(device.gamepad ? SDL_GetGamepadAxis(device.gamepad, static_cast<SDL_GamepadAxis>(i))
                                                : SDL_GetJoystickAxis(device.joystick, i));
        }
        axis_start_.push_back(std::move(axes));
    }
}

void InputManager::SetBinding(BindingCell cell, const std::string& source) {
    if (edit_profile_)
        profile_bindings[BindingId(cell.group, cell.row, cell.slot)] = source;
    else
        Controls(shared_bindings, cell.group)[cell.row].*BindingSlots[cell.slot] = source;
    CancelCapture();
}

void InputManager::Captured(BindingCell cell, bool keyboard, const std::string& source) {
    const bool append = append_;
    CancelCapture();
    if (on_capture_) on_capture_(cell, keyboard, append, source);
}

bool InputManager::ProcessEvent(const SDL_Event& event) {
    if (!open || !capture_) return false;
    const auto cell = *capture_;
    const auto kind = capture_kind_;
    if (event.type == SDL_EVENT_KEY_DOWN) {
        if (event.key.scancode == SDL_SCANCODE_ESCAPE) CancelCapture();
        else if (kind == CaptureKind::Keyboard && !event.key.repeat && event.key.scancode != SDL_SCANCODE_UNKNOWN)
            Captured(cell, true, SDL_GetScancodeName(event.key.scancode));
        return true;
    }
    if (event.type == SDL_EVENT_KEY_UP) return true;
    if (kind == CaptureKind::Keyboard) return false;

    const bool mapped = event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    SDL_JoystickID id;
    switch (event.type) {
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: id = event.gaxis.which; break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: id = event.gbutton.which; break;
    case SDL_EVENT_JOYSTICK_AXIS_MOTION: id = event.jaxis.which; break;
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN: id = event.jbutton.which; break;
    case SDL_EVENT_JOYSTICK_HAT_MOTION: id = event.jhat.which; break;
    default: return false;
    }
    const auto device = std::find_if(devices_.begin(), devices_.end(), [id](const Controller& item) { return Instance(item) == id; });
    if (device == devices_.end() || (device->gamepad != nullptr) != mapped) return true;

    if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || event.type == SDL_EVENT_JOYSTICK_AXIS_MOTION) {
        const auto axis = mapped ? event.gaxis.axis : event.jaxis.axis;
        const int value = mapped ? event.gaxis.value : event.jaxis.value;
        const auto start = std::find_if(axis_start_.begin(), axis_start_.end(),
            [id](const AxisStart& item) { return item.device == id; });
        const int initial = start != axis_start_.end() && axis < start->values.size() ? start->values[axis] : 0;
        if (std::abs(value - initial) < 16000 || std::abs(value) <= 16000) return true;
        const char* direction = value > 0 ? "+" : "-";
        if (mapped) {
            if (const auto* name = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(axis)))
                Captured(cell, false, std::string("Axis:") + direction + name);
        } else {
            Captured(cell, false, std::string("Raw axis:") + direction + std::to_string(axis));
        }
    } else if (kind == CaptureKind::Controller) {
        if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            if (const auto* name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(event.gbutton.button)))
                Captured(cell, false, name);
        } else if (event.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN) {
            Captured(cell, false, "Button " + std::to_string(event.jbutton.button));
        } else {
            for (std::size_t i = 0; i < hat_directions.size(); ++i) {
                if (!(event.jhat.value & hat_directions[i])) continue;
                Captured(cell, false, "Hat " + std::to_string(event.jhat.hat) + " " + hat_names[i]);
                break;
            }
        }
    }
    return true;
}

} // namespace m2::qt
