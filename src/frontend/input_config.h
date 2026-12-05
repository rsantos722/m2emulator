#pragma once
#include <array>
#include <map>
#include <optional>
#include <utility>
#include <span>
#include <string>
#include <string_view>
namespace m2::frontend {
inline constexpr std::array<const char*,11> PadControlNames{
    "Up", "Down", "Left", "Right", "A", "B", "C", "L", "R", "Play / Start", "Stop / X"};
inline constexpr std::array<const char*,15> JammaControlNames{
    "Coin 1", "Coin 2", "Service", "Test", "P2 Up", "P2 Down", "P2 Left", "P2 Right",
    "P2 A", "P2 B", "P2 C", "P2 L", "P2 R", "P2 Start", "P2 Stop"};
struct InputBinding {
    std::string key, alternate_key, gamepad_button;
    std::string alternate_controller{}, mouse{};
    bool operator==(const InputBinding&) const = default;
};
struct InputBindings {
    std::array<std::array<InputBinding,11>,8> pads{};
    std::array<InputBinding,15> jamma{};
    std::array<InputBinding,5> mouse{};
    std::array<InputBinding,15> flightstick{};
    // Gun 1: the Control Port lightgun, or Konami gun 1. Gun 2: Konami gun 2.
    std::array<InputBinding,4> lightgun{};
    std::array<InputBinding,4> lightgun2{};
    bool operator==(const InputBindings&) const = default;
};
using BindingOverrides = std::map<std::string, std::string>;
using ControllerAssignments = std::array<std::string, 8>;

// Values are stable: append new groups before Count.
enum class InputGroup { Pad1, Pad2, Pad3, Pad4, Pad5, Pad6, Pad7, Pad8, Jamma, Mouse, Flightstick, Lightgun, Lightgun2, Count };
inline constexpr std::array BindingSlots{
    &InputBinding::key, &InputBinding::alternate_key, &InputBinding::gamepad_button,
    &InputBinding::alternate_controller, &InputBinding::mouse};
std::span<const char* const> ControlNames(InputGroup);
std::span<InputBinding> Controls(InputBindings&, InputGroup);
std::string BindingId(InputGroup, std::size_t control, std::size_t slot);
bool IsAxis(InputGroup, std::size_t control);
// Pointer axis sources: "Mouse X" / "Mouse Y" read pointer 0, "Mouse 2 X" reads
// pointer 1, and so on. Returns {pointer index, vertical}. Hosts that can tell
// several mice apart supply one pointer per device; others supply only pointer 0.
std::optional<std::pair<std::size_t, bool>> PointerAxis(std::string_view source);
void ApplyBindingOverrides(InputBindings&, const BindingOverrides&);
BindingOverrides DiffBindings(const InputBindings& base, const InputBindings& edited);
InputBindings DefaultInputBindings();
enum class CrosshairStyle { Cross, Dot, Circle };
struct CrosshairSettings {
    CrosshairStyle style{CrosshairStyle::Cross};
    float size{10.0f}; // Radius in viewport pixels; preserves the original cross.
    std::array<float,4> color{1.0f,230.0f/255.0f,80.0f/255.0f,1.0f};
    bool operator==(const CrosshairSettings&) const = default;
};
}
