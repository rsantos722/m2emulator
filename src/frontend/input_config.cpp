#include "input_config.h"
namespace m2::frontend {
namespace {
constexpr std::array mouse_names{"Move X", "Move Y", "Left click", "Middle click", "Right click"};
constexpr std::array stick_names{"X axis", "Y axis", "Z axis", "Fire", "A", "B", "C", "Up",
    "Down", "Right", "Left", "Play", "Stop", "Left shift", "Right shift"};
constexpr std::array gun_names{"Aim X", "Aim Y", "Trigger", "Reload"};
constexpr std::array group_ids{"pad1", "pad2", "pad3", "pad4", "pad5", "pad6", "pad7", "pad8",
    "jamma", "mouse", "flightstick", "lightgun", "lightgun2"};
constexpr std::array slot_ids{"key", "alternate_key", "controller", "alternate_controller", "mouse"};
}

std::span<const char* const> ControlNames(InputGroup group) {
    switch (group) {
    case InputGroup::Jamma: return JammaControlNames;
    case InputGroup::Mouse: return mouse_names;
    case InputGroup::Flightstick: return stick_names;
    case InputGroup::Lightgun:
    case InputGroup::Lightgun2: return gun_names;
    default: return PadControlNames;
    }
}

std::span<InputBinding> Controls(InputBindings& bindings, InputGroup group) {
    switch (group) {
    case InputGroup::Jamma: return bindings.jamma;
    case InputGroup::Mouse: return bindings.mouse;
    case InputGroup::Flightstick: return bindings.flightstick;
    case InputGroup::Lightgun: return bindings.lightgun;
    case InputGroup::Lightgun2: return bindings.lightgun2;
    default: return bindings.pads[static_cast<std::size_t>(group)];
    }
}

std::string BindingId(InputGroup group, std::size_t control, std::size_t slot) {
    // Control indices are part of the saved format. Append new controls to each group.
    return std::string(group_ids[static_cast<std::size_t>(group)]) + "." +
        std::to_string(control) + "." + slot_ids[slot];
}

bool IsAxis(InputGroup group, std::size_t control) {
    return ((group == InputGroup::Mouse || group == InputGroup::Lightgun || group == InputGroup::Lightgun2) && control < 2) ||
        (group == InputGroup::Flightstick && control < 3);
}

std::optional<std::pair<std::size_t, bool>> PointerAxis(std::string_view source) {
    if (!source.starts_with("Mouse ") || source.size() < 7) return std::nullopt;
    const char axis = source.back();
    if (axis != 'X' && axis != 'Y') return std::nullopt;
    const auto middle = source.substr(6, source.size() - 7);
    std::size_t index = 0;
    if (!middle.empty()) {
        // "Mouse 2 X": a one-based device number followed by a space.
        if (middle.size() < 2 || middle.back() != ' ') return std::nullopt;
        for (const char c : middle.substr(0, middle.size() - 1)) {
            if (c < '0' || c > '9') return std::nullopt;
            index = index * 10 + static_cast<std::size_t>(c - '0');
        }
        if (index == 0) return std::nullopt;
        --index;
    }
    return std::pair{index, axis == 'Y'};
}

void ApplyBindingOverrides(InputBindings& bindings, const BindingOverrides& overrides) {
    if (overrides.empty()) return;
    for (int n = 0; n < static_cast<int>(InputGroup::Count); ++n) {
        const auto group = static_cast<InputGroup>(n);
        auto controls = Controls(bindings, group);
        for (std::size_t i = 0; i < controls.size(); ++i) {
            for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot) {
                if (const auto it = overrides.find(BindingId(group, i, slot)); it != overrides.end())
                    controls[i].*BindingSlots[slot] = it->second;
            }
        }
    }
}

BindingOverrides DiffBindings(const InputBindings& base, const InputBindings& edited) {
    auto before = base;
    auto after = edited;
    BindingOverrides overrides;
    for (int n = 0; n < static_cast<int>(InputGroup::Count); ++n) {
        const auto group = static_cast<InputGroup>(n);
        const auto controls = Controls(after, group);
        const auto inherited = Controls(before, group);
        for (std::size_t i = 0; i < controls.size(); ++i) {
            for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot) {
                const auto member = BindingSlots[slot];
                if (inherited[i].*member != controls[i].*member)
                    overrides.emplace(BindingId(group, i, slot), controls[i].*member);
            }
        }
    }
    return overrides;
}

InputBindings DefaultInputBindings() {
    InputBindings result;
    constexpr const char* keys[]{"Up","Down","Left","Right","Z","X","C","Q","E","Return","Backspace"};
    constexpr const char* buttons[]{"DpadUp","DpadDown","DpadLeft","DpadRight","South","East","West","LeftShoulder","RightShoulder","Start","Back"};
    constexpr const char* directions[]{"Axis:-lefty", "Axis:+lefty", "Axis:-leftx", "Axis:+leftx"};
    for (auto& pad : result.pads)
        for (std::size_t i = 0; i < pad.size(); ++i) {
            pad[i].gamepad_button = buttons[i];
            if (i < 4) pad[i].alternate_controller = directions[i];
        }
    for (std::size_t i = 0; i < result.pads[0].size(); ++i) result.pads[0][i].key = keys[i];
    result.pads[0][7].alternate_key="A";
    result.pads[0][8].alternate_key="S";
    result.pads[0][10].alternate_key="Right Shift";
    constexpr const char* jamma[]{"5","6","9","F3","W","S","A","D","J","K","L","","","2",""};
    for (std::size_t i=0;i<15;++i) result.jamma[i].key=jamma[i];
    result.jamma[0].gamepad_button="Back";
    result.jamma[1].gamepad_button="Back";
    result.mouse[0].gamepad_button = "Mouse X";
    result.mouse[1].gamepad_button = "Mouse Y";
    result.mouse[2].mouse = "Left";
    result.mouse[3].mouse = "Middle";
    result.mouse[4].mouse = "Right";
    result.flightstick[0].gamepad_button = "Axis:+leftx";
    result.flightstick[1].gamepad_button = "Axis:+lefty";
    result.flightstick[2].gamepad_button = "Axis:+rightx";
    result.flightstick[3].gamepad_button = "South";
    result.lightgun[0].gamepad_button = "Mouse X";
    result.lightgun[1].gamepad_button = "Mouse Y";
    result.lightgun[2].mouse = "Left";
    result.lightgun[3].mouse = "Right";
    // Each gun also reads its player's controller: right stick aims, triggers fire and reload.
    for (auto* gun : {&result.lightgun, &result.lightgun2}) {
        (*gun)[2].alternate_controller = "Axis:+righttrigger";
        (*gun)[3].alternate_controller = "Axis:+lefttrigger";
    }
    result.lightgun2[0].gamepad_button = "Axis:+rightx";
    result.lightgun2[1].gamepad_button = "Axis:+righty";
    return result;
}
}
