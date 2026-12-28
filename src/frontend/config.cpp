#include "config.h"
#include "zip_rom.h"
#include "software_db.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <array>
#include <string_view>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <type_traits>
namespace m2::frontend {
using Json = nlohmann::ordered_json;
NLOHMANN_JSON_SERIALIZE_ENUM(HardwarePreset, {
    {HardwarePreset::FZ35S, "FZ35S"}, {HardwarePreset::FZ35S, "ConsumerFZ35S"},
    {HardwarePreset::FZ21S, "FZ21S"}, {HardwarePreset::FZ21S, "ConsumerFZ21S"},
    {HardwarePreset::DevKit16MB, "DevKit16MB"}, {HardwarePreset::KonamiArcade, "KonamiArcade"}})
NLOHMANN_JSON_SERIALIZE_ENUM(ControlPortMode, {
    {ControlPortMode::Pads, "Pads"}, {ControlPortMode::Mouse, "Mouse"},
    {ControlPortMode::Flightstick, "Flightstick"}, {ControlPortMode::Lightgun, "Lightgun"},
    {ControlPortMode::Lightgun, "ConsumerLightgun"}})
void to_json(Json& j, const InputBinding& c) {
    j=Json{{"key",c.key},{"alternate_key",c.alternate_key},{"gamepad_button",c.gamepad_button}};
    j["alternate_controller"] = c.alternate_controller;
    j["mouse"] = c.mouse;
}
void from_json(const Json& j, InputBinding& c) {
    if (!j.is_object()) throw std::runtime_error("binding must be an object");
    c.key=j.value("key",c.key);c.alternate_key=j.value("alternate_key",c.alternate_key);
    c.gamepad_button=j.value("gamepad_button",c.gamepad_button);
    c.alternate_controller = j.value("alternate_controller", c.alternate_controller);
    c.mouse = j.value("mouse", c.mouse);
}
void to_json(Json& j, const InputBindings& c) {
    j=Json{{"pads",c.pads},{"jamma",c.jamma},{"mouse",c.mouse},
        {"flightstick",c.flightstick},{"lightgun",c.lightgun},{"lightgun2",c.lightgun2}};
}
void from_json(const Json& j, InputBindings& c) {
    if (!j.is_object()) throw std::runtime_error("input_bindings must be an object");
    c=DefaultInputBindings();
    if (j.contains("pads")) {
        const auto& pads=j.at("pads");
        if (!pads.is_array() || (pads.size()!=2 && pads.size()!=c.pads.size()))
            throw std::runtime_error("pads must have two or eight binding sets");
        for (std::size_t i=0;i<pads.size();++i) {
            if (!pads[i].is_array() || pads[i].size()!=11) throw std::runtime_error("pad must have eleven bindings");
            for (std::size_t k=0;k<11;++k) from_json(pads[i][k],c.pads[i][k]);
        }
    }
    const auto read_group = [&](const char* name, auto& bindings) {
        if (!j.contains(name)) return;
        const auto& group = j.at(name);
        if (!group.is_array() || group.size() != bindings.size())
            throw std::runtime_error(std::string("Invalid binding count for ") + name);
        for (std::size_t i = 0; i < bindings.size(); ++i) from_json(group[i], bindings[i]);
    };
    read_group("jamma", c.jamma);
    read_group("mouse", c.mouse);
    read_group("flightstick", c.flightstick);
    // Older files stored a fifth "aim second arcade gun" modifier; drop it.
    if (j.contains("lightgun") && j.at("lightgun").is_array() && j.at("lightgun").size() == 5) {
        for (std::size_t i = 0; i < c.lightgun.size(); ++i) from_json(j.at("lightgun")[i], c.lightgun[i]);
    } else {
        read_group("lightgun", c.lightgun);
    }
    read_group("lightgun2", c.lightgun2);
}
void to_json(Json& j, const CrosshairSettings& c) {
    const char* styles[]{"Cross","Dot","Circle"};
    j=Json{{"crosshair_style",styles[static_cast<int>(c.style)]},{"crosshair_size",c.size},{"crosshair_color",c.color}};
}
void from_json(const Json& j, CrosshairSettings& c) {
    if (!j.is_object()) throw std::runtime_error("crosshair must be an object");
    const auto style=j.value("crosshair_style",std::string("Cross"));
    if (style!="Cross" && style!="Dot" && style!="Circle") throw std::runtime_error("Unknown crosshair style");
    c.style=style=="Dot"?CrosshairStyle::Dot:style=="Circle"?CrosshairStyle::Circle:CrosshairStyle::Cross;
    c.size=j.value("crosshair_size",c.size);
    if (j.contains("crosshair_color") && (!j.at("crosshair_color").is_array() || j.at("crosshair_color").size()!=4))
        throw std::runtime_error("crosshair_color must contain four RGBA values");
    c.color=j.value("crosshair_color",c.color);
    if (!std::isfinite(c.size) || c.size<1 || c.size>100) throw std::runtime_error("crosshair_size must be 1-100");
    for (float value:c.color) if (!std::isfinite(value) || value<0 || value>1) throw std::runtime_error("crosshair_color must contain RGBA values in 0-1");
}
namespace {
template<class T> void Read(const Json& j, const char* key, T& value) {
    if (!j.contains(key)) return;
    const auto& input = j.at(key);
    if constexpr (std::is_integral_v<T> && !std::is_same_v<T,bool>) {
        if (!input.is_number_integer() || input < std::numeric_limits<T>::min() || input > std::numeric_limits<T>::max())
            throw std::runtime_error(std::string(key) + " must be an integer in range");
    }
    input.get_to(value);
}
template<class T> void Read(const Json& j, const char* key, std::optional<T>& value) {
    if (j.contains(key) && !j.at(key).is_null()) { T parsed{}; Read(j,key,parsed); value = std::move(parsed); }
}
void Validate(const LaunchConfigOverrides& c) {
    if (c.ram_mib && *c.ram_mib != 0 && *c.ram_mib != 8 && *c.ram_mib != 16)
        throw std::runtime_error("ram_mib must be 0, 8 or 16");
    if (c.pad_count && (*c.pad_count < 1 || *c.pad_count > 8)) throw std::runtime_error("pad_count must be 1-8");
    if (c.arcade_dips && (*c.arcade_dips < 0 || *c.arcade_dips > 255)) throw std::runtime_error("arcade_dips must be 0-255");
}
bool ReadFile(const std::filesystem::path& path, std::string& data, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { error = "Cannot open " + path.string(); return false; }
    data.assign(std::istreambuf_iterator<char>(f), {});
    if (f.bad()) { error = "Cannot read " + path.string(); return false; }
    return true;
}
bool WriteFile(const std::filesystem::path& path, const std::string& data, std::string& error) {
    std::ofstream f(path, std::ios::binary);
    f << data << '\n'; f.close();
    if (!f) { error = "Cannot save " + path.string(); return false; }
    error.clear(); return true;
}
}
std::string Serialize(const GlobalSettings& c) {
    Json j = Json::object();
    j["control_port_mode"] = c.control_port_mode;
    j["pad_count"] = c.pad_count;
    j["input_bindings"] = c.input_bindings;
    j["controller_assignments"] = c.controller_assignments;
    j["crosshair"] = c.crosshair;
    j["fz35s_rom"] = c.fz35s_rom;
    j["fz21s_rom"] = c.fz21s_rom;
    j["devkit_rom"] = c.devkit_rom;
    j["devkit_dbinfo"] = c.devkit_dbinfo;
    j["saves_dir"] = c.saves_dir;
    j["library_dirs"] = c.library_dirs;
    if (!c.dismissed_media_prompts.empty()) j["dismissed_media_prompts"] = c.dismissed_media_prompts;
    j["isolate_saves_per_title"] = c.isolate_saves_per_title;
    j["scale"] = c.scale;
    j["integer_scale"] = c.integer_scale;
    j["keep_aspect"] = c.keep_aspect;
    j["show_crosshair"] = c.show_crosshair;
    j["auto_hide_menu_in_fullscreen"] = c.auto_hide_menu_in_fullscreen;
    j["audio_stretch"] = c.audio_stretch;
    return j.dump(2);
}
std::string Serialize(const LaunchConfigOverrides& c) {
    Json j = Json::object();
    if (c.input_bindings) j["input_bindings"] = *c.input_bindings;
    if (!c.binding_overrides.empty()) j["binding_overrides"] = c.binding_overrides;
    if (c.crosshair) j["crosshair"] = *c.crosshair;
    if (c.preset) j["preset"] = *c.preset;
    if (c.profile) j["profile"] = *c.profile;
    if (c.boot_rom) j["boot_rom"] = *c.boot_rom;
    if (c.dbinfo) j["dbinfo"] = *c.dbinfo;
    if (c.disc_path) j["disc_path"] = *c.disc_path;
    if (c.hard_disk_path) j["hard_disk_path"] = *c.hard_disk_path;
    if (c.superdisk_path) j["superdisk_path"] = *c.superdisk_path;
    if (c.remote_dir) j["remote_dir"] = *c.remote_dir;
    if (c.ymz_rom_path) j["ymz_rom_path"] = *c.ymz_rom_path;
    if (c.nvram_path) j["nvram_path"] = *c.nvram_path;
    if (c.storage_card_path) j["storage_card_path"] = *c.storage_card_path;
    if (c.storage_card_rom_path) j["storage_card_rom_path"] = *c.storage_card_rom_path;
    if (c.sram_path) j["sram_path"] = *c.sram_path;
    if (c.eeprom_path) j["eeprom_path"] = *c.eeprom_path;
    if (c.timekeeper_path) j["timekeeper_path"] = *c.timekeeper_path;
    if (c.ram_mib) j["ram_mib"] = *c.ram_mib;
    if (c.diag_port) j["diag_port"] = *c.diag_port;
    if (c.arcade_dips) j["arcade_dips"] = *c.arcade_dips;
    if (c.arcade_hires) j["arcade_hires"] = *c.arcade_hires;
    if (c.control_port_mode) j["control_port_mode"] = *c.control_port_mode;
    if (c.pad_count) j["pad_count"] = *c.pad_count;
    if (c.arcade_lightgun_crosshair) j["arcade_lightgun_crosshair"] = *c.arcade_lightgun_crosshair;
    if (c.startup_commands) j["startup_commands"] = *c.startup_commands;
    return j.dump(2);
}
bool Deserialize(const std::string& data, GlobalSettings& out, std::string& error) {
    try {
        const auto j = Json::parse(data);
        if (!j.is_object()) throw std::runtime_error("Expected JSON object");
        GlobalSettings c;
        Read(j, "control_port_mode", c.control_port_mode);
        Read(j, "pad_count", c.pad_count);
        if (c.pad_count<1 || c.pad_count>8) throw std::runtime_error("pad_count must be 1-8");
        if (j.contains("control_port_mode") && j["control_port_mode"]!="Pads" && j["control_port_mode"]!="Mouse" && j["control_port_mode"]!="Flightstick" && j["control_port_mode"]!="Lightgun" && j["control_port_mode"]!="ConsumerLightgun") throw std::runtime_error("Unknown control port mode");
        Read(j, "input_bindings", c.input_bindings);
        if (const auto it = j.find("controller_assignments"); it != j.end()) {
            if (!it->is_array() || it->size() != c.controller_assignments.size())
                throw std::runtime_error("controller_assignments must have eight slots");
            Read(j, "controller_assignments", c.controller_assignments);
        }
        Read(j, "crosshair", c.crosshair);
        Read(j, "fz35s_rom", c.fz35s_rom);
        Read(j, "fz21s_rom", c.fz21s_rom);
        Read(j, "devkit_rom", c.devkit_rom);
        Read(j, "devkit_dbinfo", c.devkit_dbinfo);
        Read(j, "saves_dir", c.saves_dir);
        Read(j, "library_dirs", c.library_dirs);
        Read(j, "dismissed_media_prompts", c.dismissed_media_prompts);
        Read(j, "isolate_saves_per_title", c.isolate_saves_per_title);
        Read(j, "scale", c.scale);
        Read(j, "integer_scale", c.integer_scale);
        Read(j, "keep_aspect", c.keep_aspect);
        Read(j, "show_crosshair", c.show_crosshair);
        Read(j, "auto_hide_menu_in_fullscreen", c.auto_hide_menu_in_fullscreen);
        Read(j, "audio_stretch", c.audio_stretch);
        if (c.scale < 1 || c.scale > 4) throw std::runtime_error("scale must be 1-4");
        out = std::move(c); error.clear(); return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}
bool Deserialize(const std::string& data, LaunchConfigOverrides& out, std::string& error) {
    try {
        const auto j = Json::parse(data);
        if (!j.is_object()) throw std::runtime_error("Expected JSON object");
        LaunchConfigOverrides c;
        Read(j, "input_bindings", c.input_bindings);
        if (const auto it = j.find("binding_overrides"); it != j.end()) {
            if (!it->is_object()) throw std::runtime_error("binding_overrides must be an object");
            Read(j, "binding_overrides", c.binding_overrides);
        }
        Read(j, "crosshair", c.crosshair);
        Read(j, "preset", c.preset);
        Read(j, "profile", c.profile);
        Read(j, "boot_rom", c.boot_rom);
        Read(j, "dbinfo", c.dbinfo);
        Read(j, "disc_path", c.disc_path);
        Read(j, "hard_disk_path", c.hard_disk_path);
        Read(j, "superdisk_path", c.superdisk_path);
        Read(j, "remote_dir", c.remote_dir);
        Read(j, "ymz_rom_path", c.ymz_rom_path);
        Read(j, "nvram_path", c.nvram_path);
        Read(j, "storage_card_path", c.storage_card_path);
        Read(j, "storage_card_rom_path", c.storage_card_rom_path);
        Read(j, "sram_path", c.sram_path);
        Read(j, "eeprom_path", c.eeprom_path);
        Read(j, "timekeeper_path", c.timekeeper_path);
        Read(j, "ram_mib", c.ram_mib);
        Read(j, "diag_port", c.diag_port);
        Read(j, "arcade_dips", c.arcade_dips);
        Read(j, "arcade_hires", c.arcade_hires);
        Read(j, "control_port_mode", c.control_port_mode);
        Read(j, "pad_count", c.pad_count);
        Read(j, "arcade_lightgun_crosshair", c.arcade_lightgun_crosshair);
        Read(j, "startup_commands", c.startup_commands);
        if (j.contains("preset") && !j["preset"].is_null() && j["preset"] != "FZ35S" && j["preset"] != "FZ21S" &&
            j["preset"] != "DevKit16MB" && j["preset"] != "KonamiArcade" && j["preset"] != "ConsumerFZ35S" && j["preset"] != "ConsumerFZ21S") throw std::runtime_error("Unknown hardware preset");
        if (j.contains("control_port_mode") && !j["control_port_mode"].is_null() && j["control_port_mode"] != "Pads" && j["control_port_mode"] != "Mouse" &&
            j["control_port_mode"] != "Flightstick" && j["control_port_mode"] != "Lightgun" && j["control_port_mode"] != "ConsumerLightgun") throw std::runtime_error("Unknown control port mode");
        Validate(c); out = std::move(c); error.clear(); return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}
LaunchConfigOverrides AsOverrides(const LaunchConfig& c) {
    LaunchConfigOverrides out;
    out.input_bindings = c.input_bindings;
    out.binding_overrides = c.profile_bindings;
    out.crosshair = c.crosshair;
    out.preset = c.preset;
    out.profile = c.profile;
    out.boot_rom = c.boot_rom;
    out.dbinfo = c.dbinfo;
    out.disc_path = c.disc_path;
    out.hard_disk_path = c.hard_disk_path;
    out.superdisk_path = c.superdisk_path;
    out.remote_dir = c.remote_dir;
    out.ymz_rom_path = c.ymz_rom_path;
    out.nvram_path = c.nvram_path;
    out.storage_card_path = c.storage_card_path;
    out.storage_card_rom_path = c.storage_card_rom_path;
    out.sram_path = c.sram_path;
    out.eeprom_path = c.eeprom_path;
    out.timekeeper_path = c.timekeeper_path;
    out.ram_mib = c.ram_mib;
    out.diag_port = c.diag_port;
    out.arcade_dips = c.arcade_dips;
    out.arcade_hires = c.arcade_hires;
    out.control_port_mode = c.control_port_mode;
    out.pad_count = c.pad_count;
    out.arcade_lightgun_crosshair = c.arcade_lightgun_crosshair;
    out.startup_commands = c.startup_commands;
    return out;
}
InputBindings ResolveInputBindings(const GlobalSettings& global, const LaunchConfigOverrides& advisory) {
    auto bindings = advisory.input_bindings.value_or(global.input_bindings);
    ApplyBindingOverrides(bindings, advisory.binding_overrides);
    return bindings;
}
LaunchConfigOverrides DiffOverrides(const LaunchConfig& base, const LaunchConfig& value) {
    auto diff = AsOverrides(value);
    const auto reference = AsOverrides(base);
    const auto drop = [](auto& field, const auto& defaults) { if (field == defaults) field.reset(); };
    drop(diff.preset, reference.preset);
    drop(diff.profile, reference.profile);
    drop(diff.boot_rom, reference.boot_rom);
    drop(diff.dbinfo, reference.dbinfo);
    drop(diff.disc_path, reference.disc_path);
    drop(diff.hard_disk_path, reference.hard_disk_path);
    drop(diff.superdisk_path, reference.superdisk_path);
    drop(diff.remote_dir, reference.remote_dir);
    drop(diff.ymz_rom_path, reference.ymz_rom_path);
    drop(diff.nvram_path, reference.nvram_path);
    drop(diff.storage_card_path, reference.storage_card_path);
    drop(diff.storage_card_rom_path, reference.storage_card_rom_path);
    drop(diff.sram_path, reference.sram_path);
    drop(diff.eeprom_path, reference.eeprom_path);
    drop(diff.timekeeper_path, reference.timekeeper_path);
    drop(diff.ram_mib, reference.ram_mib);
    drop(diff.diag_port, reference.diag_port);
    drop(diff.arcade_dips, reference.arcade_dips);
    drop(diff.arcade_hires, reference.arcade_hires);
    drop(diff.control_port_mode, reference.control_port_mode);
    drop(diff.pad_count, reference.pad_count);
    drop(diff.arcade_lightgun_crosshair, reference.arcade_lightgun_crosshair);
    drop(diff.startup_commands, reference.startup_commands);
    drop(diff.input_bindings, reference.input_bindings);
    drop(diff.crosshair, reference.crosshair);
    if (diff.binding_overrides == reference.binding_overrides) diff.binding_overrides.clear();
    return diff;
}

LaunchConfig ResolveLaunchConfig(const GlobalSettings& global, HardwarePreset preset,
                                const LaunchConfigOverrides& advisory, const LaunchConfigOverrides& user) {
    LaunchConfig c;
    c.control_port_mode=global.control_port_mode;
    c.pad_count=global.pad_count;
    c.input_bindings = ResolveInputBindings(global, advisory);
    if (user.input_bindings) {
        c.profile_bindings = DiffBindings(c.input_bindings, *user.input_bindings);
        c.input_bindings = *user.input_bindings;
    }
    for (const auto& [id, source] : user.binding_overrides) c.profile_bindings[id] = source;
    ApplyBindingOverrides(c.input_bindings, user.binding_overrides);
    c.crosshair = global.crosshair;
    c.arcade_lightgun_crosshair = global.show_crosshair;
    const auto preset_for = [](const LaunchConfigOverrides& layer) -> std::optional<HardwarePreset> {
        if (layer.preset) return layer.preset;
        if (!layer.profile) return {};
        const auto& p = *layer.profile;
        if (p == "consumer" || p == "fz35s") return HardwarePreset::FZ35S;
        if (p == "kiosk" || p == "m2x" || p == "fz21s") return HardwarePreset::FZ21S;
        if (p == "devkit") return HardwarePreset::DevKit16MB;
        if (p == "konami" || p == "arcade") return HardwarePreset::KonamiArcade;
        return {};
    };
    c.preset = preset_for(user).value_or(preset_for(advisory).value_or(preset));
    switch (c.preset) {
    case HardwarePreset::FZ35S: c.profile = "fz35s"; c.boot_rom = global.fz35s_rom; break;
    case HardwarePreset::FZ21S: c.profile = "kiosk"; c.boot_rom = global.fz21s_rom; break;
    case HardwarePreset::DevKit16MB: c.profile = "devkit"; c.boot_rom = global.devkit_rom; c.dbinfo = global.devkit_dbinfo; break;
    case HardwarePreset::KonamiArcade: c.profile = "konami"; break;
    }
    if (!global.saves_dir.empty()) {
        const auto dir = std::filesystem::path(global.saves_dir);
        if (c.preset == HardwarePreset::KonamiArcade) {
            c.eeprom_path = (dir / "konami.eeprom").string(); c.timekeeper_path = (dir / "konami.timekeeper").string();
        } else c.nvram_path = (dir / "battery.nvram").string();
    }
    for (const auto* layer : {&advisory, &user}) {
        if (layer->crosshair) c.crosshair = *layer->crosshair;
        if (layer->profile && !(layer == &advisory && user.preset)) c.profile = *layer->profile;
        if (layer->boot_rom) c.boot_rom = *layer->boot_rom;
        if (layer->dbinfo) c.dbinfo = *layer->dbinfo;
        if (layer->disc_path) c.disc_path = *layer->disc_path;
        if (layer->hard_disk_path) c.hard_disk_path = *layer->hard_disk_path;
        if (layer->superdisk_path) c.superdisk_path = *layer->superdisk_path;
        if (layer->remote_dir) c.remote_dir = *layer->remote_dir;
        if (layer->ymz_rom_path) c.ymz_rom_path = *layer->ymz_rom_path;
        if (layer->nvram_path) c.nvram_path = *layer->nvram_path;
        if (layer->storage_card_path) c.storage_card_path = *layer->storage_card_path;
        if (layer->storage_card_rom_path) c.storage_card_rom_path = *layer->storage_card_rom_path;
        if (layer->sram_path) c.sram_path = *layer->sram_path;
        if (layer->eeprom_path) c.eeprom_path = *layer->eeprom_path;
        if (layer->timekeeper_path) c.timekeeper_path = *layer->timekeeper_path;
        if (layer->ram_mib) c.ram_mib = *layer->ram_mib;
        if (layer->diag_port) c.diag_port = *layer->diag_port;
        if (layer->arcade_dips) c.arcade_dips = *layer->arcade_dips;
        if (layer->arcade_hires) c.arcade_hires = *layer->arcade_hires;
        if (layer->control_port_mode) c.control_port_mode = *layer->control_port_mode;
        if (layer->pad_count) c.pad_count = *layer->pad_count;
        if (layer->arcade_lightgun_crosshair) c.arcade_lightgun_crosshair = *layer->arcade_lightgun_crosshair;
        if (layer->startup_commands) c.startup_commands = *layer->startup_commands;
    }
    if (c.preset == HardwarePreset::DevKit16MB && c.dbinfo.empty() && !c.boot_rom.empty())
        c.dbinfo = FindDebuggerInfo(c.boot_rom).string();
    return c;
}
std::filesystem::path FindDebuggerInfo(const std::filesystem::path& boot_rom) {
    // The SDK release folder pairs each debug ROM with the dbinfo built for the
    // same memory map: ROM.m2.flash.debug/dbinfo.flash, ROM.m2.16.debug/dbinfo.16M,
    // ROM.m2.debug/dbinfo.8M. A mismatched blob points the debugger mailboxes at
    // the wrong SDRAM page, so only a same-flavour match is accepted.
    std::string name = boot_rom.filename().string();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    const char* candidate = name.find("flash") != name.npos ? "dbinfo.flash"
                          : name.find(".16") != name.npos   ? "dbinfo.16M"
                                                            : "dbinfo.8M";
    const auto path = boot_rom.parent_path() / candidate;
    std::ifstream f(path, std::ios::binary);
    std::array<unsigned char, 8> header{};
    if (!f.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()))) return {};
    const bool magic = header[0] == 0xe3 && header[1] == 0x6c && header[2] == 0xa3 && header[3] == 0xc8;
    const bool version = header[4] == 0 && header[5] == 0 && header[6] == 0 && header[7] == 3;
    return magic && version ? path : std::filesystem::path{};
}
bool LoadSettings(const std::filesystem::path& p, GlobalSettings& c, std::string& e) { std::string d; return ReadFile(p,d,e) && Deserialize(d,c,e); }
bool LoadProfile(const std::filesystem::path& p, LaunchConfigOverrides& c, std::string& e) { std::string d; return ReadFile(p,d,e) && Deserialize(d,c,e); }
bool SaveSettings(const std::filesystem::path& p, const GlobalSettings& c, std::string& e) { return WriteFile(p,Serialize(c),e); }
bool SaveProfile(const std::filesystem::path& p, const LaunchConfigOverrides& c, std::string& e) { return WriteFile(p,Serialize(c),e); }
BootRomInspection InspectBootRom(const std::filesystem::path& path) {
    auto extension=path.extension().string();
    std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    if (extension==".zip") {
        std::vector<std::uint8_t> boot,ymz; std::string error;
        const bool ok=LoadBootRomAsset(path,boot,ymz,error);
        return {ok ? (ymz.empty()?"ZIP Boot ROM":"ZIP Boot ROM + YMZ280B") : "Invalid ROM ZIP: "+error,boot.size(),ok};
    }
    BootRomInspection r{"Custom Boot ROM"};
    std::error_code ec; r.size_bytes = std::filesystem::file_size(path, ec);
    if (ec) { r.size_bytes = 0; r.classification = "Boot ROM unavailable"; return r; }
    std::ifstream f(path, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(std::min<std::uintmax_t>(r.size_bytes, 2U*1024U*1024U)), '\0');
    r.readable = static_cast<bool>(f.read(bytes.data(), static_cast<std::streamsize>(bytes.size())));
    // Sizes describe common candidates, not authentication of copyrighted firmware.
    if (bytes.find("Debugger") != bytes.npos || bytes.find("Debug ROM") != bytes.npos) r.classification = "Debug / DevKit ROM";
    else if (bytes.find("KONAMI") != bytes.npos) r.classification = "Konami Arcade ROM";
    else if (r.size_bytes == 1024U*1024U) r.classification = "Panasonic FZ-35S (1 MiB)";
    else if (r.size_bytes == 2U*1024U*1024U) r.classification = "Panasonic FZ-21S (2 MiB)";
    return r;
}
namespace {
bool Blank(const std::filesystem::path& path, std::uint64_t bytes, std::string& error) {
    std::error_code ec;
    if (std::filesystem::exists(path, ec) || ec) { error = "Destination already exists or is inaccessible"; return false; }
    std::ofstream f(path, std::ios::binary);
    if (f && bytes > 0) { f.seekp(static_cast<std::streamoff>(bytes-1)); f.put(0); }
    f.close();
    if (!f) { std::filesystem::remove(path, ec); error = "Cannot create blank media"; return false; }
    error.clear(); return true;
}
}
bool CreateBlankHardDiskImage(const std::filesystem::path& p, std::uint64_t size, std::string& e) {
    if (size == 0 || size > 131072) { e = "HDD size must be 1-131072 MiB"; return false; }
    return Blank(p, size*1024U*1024U, e);
}
bool CreateBlankSuperDiskImage(const std::filesystem::path& p, std::string& e) { return Blank(p,1440U*1024U,e); }
bool ExpandConfigArguments(int argc, char** argv, const GlobalSettings& global,
                           std::vector<std::string>& arguments, std::string& error, bool display,
                           const std::filesystem::path& config_dir, const std::filesystem::path& executable_dir, LaunchConfig* resolved, std::filesystem::path* loaded_profile) {
    LaunchConfigOverrides user;
    bool commands_set = false;
    // Walk options, not values: a shell command or filename may itself be "--config".
    constexpr std::string_view value_options[] = {
        "--profile", "--cpu-mode", "--ram", "--rom", "--dbinfo", "--disc", "--hard-disk", "--superdisk", "--sram",
        "--storage-card-rom", "--storage-card", "--arcade-dips", "--eeprom", "--timekeeper", "--ymz-rom",
        "--nvram", "--remote", "--cmd", "--scale", "--max-frames", "--config", "--frames", "--steps",
        "--dump-audio", "--dump-frame", "--input", "--gun", "--mouse-input", "--pads", "--eject-disc",
        "--swap-disc", "--floppy", "--sram-disk"};
    std::vector<int> options;
    std::vector<bool> omitted(static_cast<std::size_t>(argc),false);
    for (int i=1; i<argc; ++i) {
        options.push_back(i);
        const std::string_view arg = argv[i];
        if (arg == "--config") {
            omitted[static_cast<std::size_t>(i)] = true;
            if (i+1 >= argc) { error = "--config requires a path"; return false; }
            omitted[static_cast<std::size_t>(i+1)] = true;
            LaunchConfigOverrides next;
            if (!LoadProfile(argv[i+1], next, error)) return false;
            user = std::move(next);
            if (loaded_profile) *loaded_profile = argv[i+1];
        }
        if (arg == "--cmd") commands_set = true;
        if (std::find(std::begin(value_options),std::end(value_options),arg) != std::end(value_options) && i+1<argc) ++i;
    }
    // Explicit profile selects the global ROM slot before profile-file overrides.
    for (int i : options) if (std::string_view(argv[i]) == "--profile" && i+1<argc) {
        const std::string_view v = argv[i+1];
        user.profile = std::string(v);
        if (v == "consumer" || v == "fz35s") user.preset = HardwarePreset::FZ35S;
        if (v == "fz21s" || v == "kiosk" || v == "m2x") user.preset = HardwarePreset::FZ21S;
        if (v == "devkit") user.preset = HardwarePreset::DevKit16MB;
        if (v == "konami" || v == "arcade") user.preset = HardwarePreset::KonamiArcade;
    }
    std::string disc=user.disc_path.value_or(""), rom=user.boot_rom.value_or("");
    for (int i:options) if (i+1<argc) {
        if (std::string_view(argv[i])=="--disc") disc=argv[i+1];
        if (std::string_view(argv[i])=="--rom") rom=argv[i+1];
    }
    auto c=ResolveLaunchConfig(global,HardwarePreset::FZ35S,{},user);
    auto ext=std::filesystem::path(rom).extension().string();
    std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char ch){return static_cast<char>(std::tolower(ch));});
    if (!disc.empty() || ext==".zip") {
        const auto media=FingerprintMedia(!disc.empty()?disc:rom);
        const auto db=LoadSoftwareDatabase(config_dir,executable_dir.empty()?std::filesystem::path(argv[0]).parent_path():executable_dir);
        c=ResolveMediaLaunchConfig(global,media,db.Match(media),user);
        // A direct ZIP boot option selects Konami unless the user chose a profile.
        if (ext==".zip" && !user.preset && !user.profile) {
            auto arcade=user; arcade.preset=HardwarePreset::KonamiArcade;
            c=ResolveMediaLaunchConfig(global,media,db.Match(media),arcade);
        }
        if (!rom.empty()) c.boot_rom=rom;
    }
    if (resolved) *resolved = c;
    arguments = {argv[0]};
    const auto add = [&](const char* flag, const std::string& value) { if (!value.empty()) { arguments.emplace_back(flag); arguments.push_back(value); } };
    add("--profile", c.profile);
    add("--rom", c.boot_rom);
    add("--dbinfo", c.dbinfo);
    add("--disc", c.disc_path);
    add("--hard-disk", c.hard_disk_path);
    add("--superdisk", c.superdisk_path);
    add("--remote", c.remote_dir);
    add("--ymz-rom", c.ymz_rom_path);
    add("--nvram", c.nvram_path);
    add("--storage-card", c.storage_card_path);
    add("--storage-card-rom", c.storage_card_rom_path);
    add("--sram", c.sram_path);
    add("--eeprom", c.eeprom_path);
    add("--timekeeper", c.timekeeper_path);
    if (c.ram_mib) add("--ram", std::to_string(c.ram_mib));
    add("--pads", std::to_string(c.pad_count));
    if (c.diag_port) arguments.emplace_back("--diag-port");
    if (c.arcade_hires) arguments.emplace_back("--arcade-hires");
    if ((user.arcade_dips || c.arcade_dips != 255) && (c.profile == "konami" || c.profile == "arcade" || c.arcade_dips != 255)) { const char* hex="0123456789abcdef"; std::string s; s+=hex[c.arcade_dips/16]; s+=hex[c.arcade_dips%16]; add("--arcade-dips", s); }
    // A CLI device selector supersedes the profile's device selector.
    bool device = false;
    for (int i : options) { const std::string_view a=argv[i]; device |= a=="--mouse" || a=="--flightstick" || a=="--consumer-lightgun" || a=="--lightgun" || a=="--pads"; }
    if (!device) {
        if (c.control_port_mode == ControlPortMode::Mouse) arguments.emplace_back("--mouse");
        if (c.control_port_mode == ControlPortMode::Flightstick) arguments.emplace_back("--flightstick");
        if (c.control_port_mode == ControlPortMode::Lightgun) arguments.emplace_back("--lightgun");
    }
    if (display && c.arcade_lightgun_crosshair) arguments.emplace_back("--crosshair");
    if (!commands_set) for (const auto& cmd : c.startup_commands) add("--cmd",cmd);
    for (int i=1; i<argc; ++i) if (!omitted[static_cast<std::size_t>(i)]) arguments.emplace_back(argv[i]);
    return true;
}
} // namespace m2::frontend
