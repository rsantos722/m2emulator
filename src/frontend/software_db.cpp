#include "software_db.h"
#include "zip_rom.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string_view>
namespace m2::frontend {
namespace {
std::string Lower(std::string s) {
    for (auto& c:s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::vector<std::string> Keys(const nlohmann::json& j,const char* key) {
    if (!j.contains(key)) return {};
    auto out=j[key].is_string()?std::vector<std::string>{j[key].get<std::string>()}:j[key].get<std::vector<std::string>>();
    if (out.empty() || std::any_of(out.begin(),out.end(),[](const auto& s){return s.empty();})) throw std::runtime_error("Empty database matching key");
    return out;
}
bool ValidSetStem(const std::string& value) {
    return value.empty() || (value!="." && value!=".." && value.find_first_of("/\\:")==std::string::npos);
}
bool IsKonamiBootRom(const std::filesystem::path& path) {
    // Konami M2 boot ROMs are 2 MiB; rejecting smaller generic ZIP members avoids
    // accidentally selecting a sample/data archive during fallback discovery.
    constexpr std::uintmax_t kBootRomSize = 2U*1024U*1024U;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return false;
    std::vector<std::uint8_t> boot, ymz;
    std::string error;
    return LoadBootRomAsset(path, boot, ymz, error) && boot.size() == kBootRomSize;
}
void AddDirectory(std::vector<std::filesystem::path>& dirs, const std::filesystem::path& dir) {
    if (dir.empty()) return;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) return;
    const auto value = dir.lexically_normal();
    if (std::find(dirs.begin(), dirs.end(), value) == dirs.end()) dirs.push_back(value);
}
}
bool SoftwareDatabase::Load(const std::filesystem::path& path,std::string& error) {
    entries_.clear(); error.clear();
    std::error_code ec;
    if (!std::filesystem::exists(path,ec) && !ec) return true;
    try {
        std::ifstream f(path);
        if (!f) throw std::runtime_error("Cannot open software database");
        const auto json=nlohmann::json::parse(f);
        if (!json.is_object() || !json.contains("entries") || !json["entries"].is_array()) throw std::runtime_error("Software database requires an entries array");
        std::vector<SoftwareEntry> entries;
        std::set<std::string> seen_titles;
        for (const auto& j:json["entries"]) {
            SoftwareEntry e;
            e.volume_labels=Keys(j,"volume_label"); e.arcade_sets=Keys(j,"arcade_set"); e.fingerprints=Keys(j,"fingerprint");
            if (e.volume_labels.empty() && e.arcade_sets.empty() && e.fingerprints.empty()) throw std::runtime_error("Software entry requires a matching key");
            e.title=j.at("title").get<std::string>(); e.region=j.value("region",""); e.notes=j.value("notes",""); e.arcade_rom_set=j.value("arcade_rom_set","");
            e.boot_rom_set=j.value("boot_rom_set","");
            e.nvram_set=j.value("nvram_set","");
            e.nvram_region=j.value("nvram_region","");
            e.required_media=j.value("required_media","");
            if (j.contains("uses_media")) e.uses_media=Keys(j,"uses_media");
            e.sound_rom=j.value("sound_rom",false);
            if (e.title.empty()) throw std::runtime_error("Software entry requires a non-empty title");
            if (!seen_titles.insert(Lower(e.title)).second) throw std::runtime_error("Duplicate software entry title: " + e.title);
            if (!ValidSetStem(e.arcade_rom_set)) throw std::runtime_error("arcade_rom_set must be a ZIP stem");
            if (!ValidSetStem(e.boot_rom_set)) throw std::runtime_error("boot_rom_set must be a ZIP stem");
            if (!ValidSetStem(e.nvram_set)) throw std::runtime_error("nvram_set must be a ZIP stem");
            if (!e.nvram_region.empty() && (e.nvram_set.empty() || e.nvram_region.size()!=3 ||
                !std::all_of(e.nvram_region.begin(),e.nvram_region.end(),[](char ch){return ch>='A' && ch<='Z';})))
                throw std::runtime_error("nvram_region must be 3 uppercase letters alongside nvram_set");
            if (!e.required_media.empty() && e.required_media!="hard_disk" && e.required_media!="superdisk" && e.required_media!="storage_card")
                throw std::runtime_error("required_media must be hard_disk, superdisk or storage_card");
            for (const auto& media:e.uses_media)
                if (media!="hard_disk" && media!="superdisk" && media!="storage_card")
                    throw std::runtime_error("uses_media must list hard_disk, superdisk or storage_card");
            if (j.contains("recommended") && !Deserialize(j["recommended"].dump(),e.recommended,error)) throw std::runtime_error(error);
            entries.push_back(std::move(e));
        }
        entries_=std::move(entries); return true;
    } catch (const std::exception& e) {error=e.what(); return false;}
}
const SoftwareEntry* SoftwareDatabase::Match(const MediaFingerprint& media) const {
    const auto any_match=[](const auto& keys,const std::string& value) {
        return !keys.empty() && std::any_of(keys.begin(),keys.end(),[&](const auto& key){return Lower(key)==Lower(value);});
    };
    const SoftwareEntry* best=nullptr;
    int best_score=0;
    for (const auto& e:entries_) {
        int score=0;
        if (any_match(e.fingerprints,media.fingerprint)) {
            score=4;
        } else if (!e.volume_labels.empty() || !e.arcade_sets.empty()) {
            const bool vol_ok=e.volume_labels.empty() || any_match(e.volume_labels,media.volume_label);
            const bool set_ok=e.arcade_sets.empty() || any_match(e.arcade_sets,media.path.stem().string());
            if (vol_ok && set_ok) score=(!e.volume_labels.empty()?1:0)+(!e.arcade_sets.empty()?1:0);
        }
        if (score>best_score) { best=&e; best_score=score; }
    }
    return best;
}
SoftwareDatabase LoadSoftwareDatabase(const std::filesystem::path& config,const std::filesystem::path& executable) {
    std::vector<std::filesystem::path> paths;
    if (!config.empty()) paths.push_back(config/"software_db.json");
    if (!executable.empty()) {
        paths.push_back(executable/"software_db.json"); paths.push_back(executable/"data/software_db.json");
        paths.push_back(executable/"../../data/software_db.json");
        paths.push_back(executable/"../share/m2emulator/data/software_db.json");
    }
    paths.emplace_back(M2_SOFTWARE_DB_PATH);
    for (const auto& path:paths) {
        std::error_code ec;
        if (!std::filesystem::exists(path,ec)) continue;
        SoftwareDatabase db; std::string error; db.Load(path,error); return db;
    }
    return {};
}
namespace {
// Konami set folders: beside the media (and one level up) and in each library
// folder, including the conventional bootroms/, roms/ and konami/ subfolders.
std::vector<std::filesystem::path> KonamiSetDirectories(const GlobalSettings& global,const MediaFingerprint& media) {
    std::vector<std::filesystem::path> dirs;
    const auto parent=media.path.parent_path();
    for (const auto& base : {parent,parent.parent_path()}) {
        AddDirectory(dirs,base/"bootroms"/"konami");
        AddDirectory(dirs,base/"bootroms");
        AddDirectory(dirs,base/"roms"/"konami");
        AddDirectory(dirs,base/"roms");
        AddDirectory(dirs,base/"konami");
        AddDirectory(dirs,base);
    }
    for (const auto& folder : global.library_dirs) {
        const std::filesystem::path lib=folder;
        AddDirectory(dirs,lib/"bootroms"/"konami");
        AddDirectory(dirs,lib/"bootroms");
        AddDirectory(dirs,lib/"roms"/"konami");
        AddDirectory(dirs,lib/"roms");
        AddDirectory(dirs,lib/"konami");
        AddDirectory(dirs,lib);
        AddDirectory(dirs,lib.parent_path()/"bootroms"/"konami");
    }
    return dirs;
}
}
std::filesystem::path FindKonamiNvramSet(const GlobalSettings& global,const MediaFingerprint& media,const std::string& set) {
    if (set.empty()) return {};
    const auto has_defaults=[&](const std::filesystem::path& path) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path,ec)) return false;
        std::vector<std::uint8_t> eeprom,timekeeper;
        return LoadKonamiNvramDefaults(path,set,eeprom,timekeeper) && (!eeprom.empty() || !timekeeper.empty());
    };
    if (media.media_kind==MediaKind::ArcadeZip && media.path.stem()==set && has_defaults(media.path)) return media.path;
    const auto dirs=KonamiSetDirectories(global,media);
    for (const auto& dir : dirs)
        if (has_defaults(dir/(set+".zip"))) return dir/(set+".zip");
    // A clone's NVRAM may live in its parent's merged set (hellngt/ inside evilngt.zip).
    constexpr std::string_view parents[]{"btltryst","heatof11","evilngt","totlvice","polystar"};
    for (const auto parent : parents)
        for (const auto& dir : dirs)
            if (parent!=set && has_defaults(dir/(std::string(parent)+".zip"))) return dir/(std::string(parent)+".zip");
    return {};
}
std::filesystem::path FindKonamiBootRom(const GlobalSettings& global,const MediaFingerprint& media,
                                        const std::string& set,const std::string& donor) {
    const auto dirs=KonamiSetDirectories(global,media);
    std::vector<std::string> sets;
    const auto add_set=[&](const std::string& value) {
        if (value.empty() || std::find(sets.begin(),sets.end(),value)!=sets.end()) return;
        sets.push_back(value);
    };
    add_set(set); add_set(donor);
    // Known complete M2 boot/sample sets, ordered by boot ROM family. These
    // only run after the title's own set failed to provide a 2 MiB boot ROM
    // (clone-only or partial archives). Polystars/Total Vice use 623B01;
    // Battle Tryst/Heat of Eleven/Evil Night/Hell Night use 636A01.
    constexpr std::string_view early_donors[]{"polystar","totlvice","totlvica","totlvicd","totlvicj","totlvicu"};
    constexpr std::string_view late_donors[]{"btltryst","btltrysta","heatof11","evilngt","hellngt"};
    const auto add_donors = [&](const auto& values) {
        for (const auto value : values) add_set(std::string(value));
    };
    if (set.starts_with("polystar") || set.starts_with("totlvic")) {
        add_donors(early_donors); add_donors(late_donors);
    } else {
        add_donors(late_donors); add_donors(early_donors);
    }
    for (const auto& name : sets)
        for (const auto& dir : dirs) {
            const auto path=dir/(name+".zip");
            if (IsKonamiBootRom(path)) return path;
        }
    for (const auto& dir : dirs)
        for (const auto* name : {"BOOTROM.8Q","bootrom.8q","bootrom.bin","konami.rom","konami.bin"}) {
            const auto path=dir/name;
            if (IsKonamiBootRom(path)) return path;
        }
    return {};
}
LaunchConfig ResolveMediaLaunchConfig(const GlobalSettings& global,const MediaFingerprint& media,const SoftwareEntry* entry,const LaunchConfigOverrides& user) {
    const auto preset=media.media_kind==MediaKind::Folder?HardwarePreset::DevKit16MB:media.media_kind==MediaKind::ArcadeZip?HardwarePreset::KonamiArcade:HardwarePreset::FZ35S;
    auto c=ResolveLaunchConfig(global,preset,entry?entry->recommended:LaunchConfigOverrides{},user);
    if (media.media_kind==MediaKind::Folder) c.remote_dir=media.path.string();
    else if (media.media_kind==MediaKind::Disc) c.disc_path=media.path.string();
    if (c.preset==HardwarePreset::KonamiArcade && c.boot_rom.empty()) {
        // A ZIP boots itself only when it carries a complete boot ROM. Partial
        // sets (hellngt holds just its timekeeper) fall back to a donor set.
        if (media.media_kind==MediaKind::ArcadeZip && IsKonamiBootRom(media.path)) c.boot_rom=media.path.string();
        else {
            const auto set=entry && !entry->arcade_rom_set.empty()?entry->arcade_rom_set:media.path.stem().string();
            c.boot_rom=FindKonamiBootRom(global,media,set,entry?entry->boot_rom_set:std::string{}).string();
        }
    }
    if (c.preset==HardwarePreset::KonamiArcade && entry) {
        c.nvram_defaults=FindKonamiNvramSet(global,media,entry->nvram_set).string();
        if (!c.nvram_defaults.empty()) { c.nvram_defaults_set=entry->nvram_set; c.nvram_region=entry->nvram_region; }
    }
    return c;
}
}
