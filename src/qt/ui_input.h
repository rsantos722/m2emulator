#pragma once

#include "../frontend/config.h"
#include <SDL3/SDL.h>
#include <functional>
#include <vector>

namespace m2::qt {

inline constexpr std::array MouseButtonNames{"Left", "Middle", "Right", "Back", "Forward"};

struct Controller {
    SDL_Joystick* joystick{};
    SDL_Gamepad* gamepad{};
    std::string identity;
    std::string name;
};

class InputManager {
public:
    bool open = false;
    frontend::InputBindings shared_bindings;
    frontend::BindingOverrides profile_bindings;
    frontend::ControllerAssignments assignments;

    void AddController(SDL_JoystickID);
    void RemoveController(SDL_JoystickID);
    void CloseControllers();
    void AssignControllers(const frontend::ControllerAssignments&);
    const Controller* Pad(unsigned port) const;
    void CancelCapture() { capture_.reset(); }
    bool Capturing() const { return capture_.has_value(); }
    bool ProcessEvent(const SDL_Event&);

private:
    friend class ControlsDialog;

    struct BindingCell {
        frontend::InputGroup group;
        std::size_t row, slot;
        bool operator==(const BindingCell&) const = default;
    };
    struct AxisStart {
        SDL_JoystickID device;
        std::vector<Sint16> values;
    };

    // Listen for the next key or controller input for a control. The handler
    // chooses the slot: keyboard or controller, replacing or added alongside.
    void BeginCapture(BindingCell, bool append = false);
    void Captured(BindingCell, bool keyboard, const std::string& source);
    void SetBinding(BindingCell, const std::string&);
    std::function<void(BindingCell, bool keyboard, bool append, const std::string&)> on_capture_;
    bool append_ = false;

    std::vector<Controller> devices_;
    std::array<SDL_JoystickID, 8> ports_{};
    std::vector<AxisStart> axis_start_;
    std::optional<BindingCell> capture_;
    std::size_t device_revision_ = 0;
    bool edit_profile_ = false;
};

bool BindingHeld(const frontend::InputBinding&, const bool* keys, const Controller*, Uint32 mouse_buttons = 0);
std::optional<float> ReadControllerAxis(const std::string& source, const Controller*);
}
