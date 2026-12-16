#pragma once
#include "input_config.h"
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include <cstdint>
namespace m2::frontend {
enum class HardwarePreset { FZ35S, FZ21S, DevKit16MB, KonamiArcade };
enum class ControlPortMode { Pads, Mouse, Flightstick, Lightgun };
struct GlobalSettings {
    std::string fz35s_rom{};
    std::string fz21s_rom{};
    std::string devkit_rom{};
    std::string devkit_dbinfo{};
    std::string saves_dir{};
    std::vector<std::string> library_dirs{};
    bool isolate_saves_per_title{true};
    int scale{1};
    bool integer_scale{false};
    bool keep_aspect{true};
    bool show_crosshair{false};
    bool auto_hide_menu_in_fullscreen{true};
    bool audio_stretch{true};
    ControlPortMode control_port_mode{ControlPortMode::Pads};
    int pad_count{1};
    InputBindings input_bindings{DefaultInputBindings()};
    ControllerAssignments controller_assignments{};
    CrosshairSettings crosshair;
    // "<title id>:<media>" pairs whose missing-media prompt the user turned off.
    std::vector<std::string> dismissed_media_prompts{};
    bool operator==(const GlobalSettings&) const = default;
};
struct LaunchConfig {
    HardwarePreset preset{HardwarePreset::FZ35S};
    std::string profile{};
    std::string boot_rom{};
    std::string dbinfo{};
    std::string disc_path{};
    std::string hard_disk_path{};
    std::string superdisk_path{};
    std::string remote_dir{};
    std::string ymz_rom_path{};
    std::string nvram_path{};
    std::string storage_card_path{};
    std::string storage_card_rom_path{};
    std::string sram_path{};
    std::string eeprom_path{};
    std::string timekeeper_path{};
    // Resolved only: ROM set ZIP that seeds a new or blank EEPROM/timekeeper save.
    std::string nvram_defaults{};
    // Resolved only: the MAME set to read from that ZIP (a folder in a merged set).
    std::string nvram_defaults_set{};
    // Resolved only: region code written into those defaults' headers, or empty.
    std::string nvram_region{};
    int ram_mib{0};
    bool diag_port{false};
    int arcade_dips{255};
    bool arcade_hires{false};
    ControlPortMode control_port_mode{ControlPortMode::Pads};
    int pad_count{1};
    bool arcade_lightgun_crosshair{false};
    std::vector<std::string> startup_commands{};
    InputBindings input_bindings{DefaultInputBindings()};
    BindingOverrides profile_bindings;
    CrosshairSettings crosshair;
    bool operator==(const LaunchConfig&) const = default;
};
struct LaunchConfigOverrides {
    std::optional<HardwarePreset> preset;
    std::optional<std::string> profile;
    std::optional<std::string> boot_rom;
    std::optional<std::string> dbinfo;
    std::optional<std::string> disc_path;
    std::optional<std::string> hard_disk_path;
    std::optional<std::string> superdisk_path;
    std::optional<std::string> remote_dir;
    std::optional<std::string> ymz_rom_path;
    std::optional<std::string> nvram_path;
    std::optional<std::string> storage_card_path;
    std::optional<std::string> storage_card_rom_path;
    std::optional<std::string> sram_path;
    std::optional<std::string> eeprom_path;
    std::optional<std::string> timekeeper_path;
    std::optional<int> ram_mib;
    std::optional<bool> diag_port;
    std::optional<int> arcade_dips;
    std::optional<bool> arcade_hires;
    std::optional<ControlPortMode> control_port_mode;
    std::optional<int> pad_count;
    std::optional<bool> arcade_lightgun_crosshair;
    std::optional<std::vector<std::string>> startup_commands;
    std::optional<InputBindings> input_bindings;
    BindingOverrides binding_overrides;
    std::optional<CrosshairSettings> crosshair;
    bool operator==(const LaunchConfigOverrides&) const = default;
};
// Locate the SDK DebuggerInfo blob that sits beside a DevKit debug ROM and
// matches its memory map. Returns an empty path when none is found.
std::filesystem::path FindDebuggerInfo(const std::filesystem::path& boot_rom);
LaunchConfig ResolveLaunchConfig(const GlobalSettings&, HardwarePreset,
                                const LaunchConfigOverrides& advisory = {},
                                const LaunchConfigOverrides& user = {});
LaunchConfigOverrides AsOverrides(const LaunchConfig&);
// Sparse override set containing only values that differ from the supplied base.
LaunchConfigOverrides DiffOverrides(const LaunchConfig& base, const LaunchConfig& value);
InputBindings ResolveInputBindings(const GlobalSettings&, const LaunchConfigOverrides& advisory = {});
std::string Serialize(const GlobalSettings&);
std::string Serialize(const LaunchConfigOverrides&);
bool Deserialize(const std::string&, GlobalSettings&, std::string& error);
bool Deserialize(const std::string&, LaunchConfigOverrides&, std::string& error);
bool LoadSettings(const std::filesystem::path&, GlobalSettings&, std::string& error);
bool LoadProfile(const std::filesystem::path&, LaunchConfigOverrides&, std::string& error);
bool SaveSettings(const std::filesystem::path&, const GlobalSettings&, std::string& error);
bool SaveProfile(const std::filesystem::path&, const LaunchConfigOverrides&, std::string& error);
struct BootRomInspection {
    std::string classification;
    std::uintmax_t size_bytes{};
    bool readable = false;
};
BootRomInspection InspectBootRom(const std::filesystem::path&);
bool CreateBlankHardDiskImage(const std::filesystem::path&, std::uint64_t size_mib, std::string& error);
bool CreateBlankSuperDiskImage(const std::filesystem::path&, std::string& error);
// Expand shared profile values before legacy arguments, preserving explicit CLI precedence.
// Optional outputs retain frontend-only settings and the source JSON path consumed by --config.
// Legacy CLI options still need parsing by the caller after expansion.
bool ExpandConfigArguments(int argc, char** argv, const GlobalSettings&,
                           std::vector<std::string>& arguments, std::string& error, bool display = false,
                           const std::filesystem::path& config_dir = {},
                           const std::filesystem::path& executable_dir = {}, LaunchConfig* resolved = nullptr,
                           std::filesystem::path* loaded_profile = nullptr);
} // namespace m2::frontend
