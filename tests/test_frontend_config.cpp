#include "config.h"
#include "input_mapping.h"
#include "m2/machine/machine.h"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2::frontend;
    const auto center = MapLightgun(320,240,640,480,true,false);
    CHECK(center.counter==165834 && center.buttons==0x80000000U && center.hits==31);
    CHECK(MapLightgun(0,0,640,480,false,false).counter==12835);
    CHECK(MapLightgun(639,479,640,480,false,false).counter<0x100000);
    CHECK(MapLightgun(-1,0,640,480,true,false).hits==0);
    CHECK(MapLightgun(320,240,640,480,false,true).counter==0);
    CHECK(MapLightgun(320,240,640,480,false,true).buttons==0x80000000U);
    CHECK(MapLightgun(0,0,0,0,false,false).hits==0);
    GlobalSettings global;
    global.fz35s_rom = "firmware/fz35s.rom"; global.fz21s_rom = "firmware/kiosk.rom";
    global.devkit_rom = "debug.rom"; global.devkit_dbinfo = "dbinfo.flash";
    global.konami_roms_dir = "arcade"; global.saves_dir = "saves";
    global.scale = 3; global.integer_scale = true; global.keep_aspect = false;
    global.show_crosshair = true; global.auto_hide_menu_in_fullscreen = false;
    GlobalSettings restored;
    std::string error;
    CHECK(Deserialize(Serialize(global),restored,error)); CHECK(global == restored);
    CHECK(!Deserialize("[]",restored,error)); CHECK(global == restored);
    CHECK(!Deserialize("{\"scale\":0}",restored,error));
    CHECK(!Deserialize("{\"scale\":\"bad\"}",restored,error));

    LaunchConfigOverrides user;
    user.preset = HardwarePreset::DevKit16MB; user.profile = "devkit";
    user.boot_rom = "custom\\path\".rom"; user.dbinfo = ""; user.ram_mib = 8;
    user.disc_path = "disc.iso"; user.hard_disk_path = "hdd.raw"; user.superdisk_path = "floppy.raw";
    user.remote_dir = "remote"; user.startup_commands = {"echo \"hello\"", "unicode: 日本語\nnew line"};
    user.diag_port = false; user.arcade_dips = 0; user.arcade_hires = false;
    user.ymz_rom_path = "ymz.rom"; user.control_port_mode = ControlPortMode::Lightgun;
    user.pad_count = 8; user.arcade_lightgun_crosshair = false;
    user.input_bindings = global.input_bindings; user.crosshair = global.crosshair;
    user.nvram_path="nvram"; user.storage_card_path="card"; user.storage_card_rom_path="card.rom";
    user.sram_path="sram"; user.eeprom_path="eeprom"; user.timekeeper_path="clock";
    LaunchConfigOverrides decoded;
    CHECK(Deserialize(Serialize(user),decoded,error)); CHECK(user == decoded);
    CHECK(!Deserialize("{\"preset\":\"Unknown\"}",decoded,error));
    CHECK(!Deserialize("{\"control_port_mode\":\"Unknown\"}",decoded,error));
    CHECK(!Deserialize("{\"ram_mib\":12}",decoded,error));
    CHECK(!Deserialize("{\"pad_count\":9}",decoded,error));
    CHECK(!Deserialize("{\"pad_count\":1.5}",decoded,error));
    CHECK(!Deserialize("{\"ram_mib\":4294967296}",decoded,error));
    CHECK(Deserialize("{\"preset\":null,\"control_port_mode\":null}",decoded,error));
    CHECK(!decoded.preset && !decoded.control_port_mode);
    CHECK(!Deserialize("{\"arcade_dips\":256}",decoded,error));
    CHECK(Deserialize("{\"disc_path\":null,\"future_key\":17}",decoded,error)); CHECK(!decoded.disc_path);
    LaunchConfigOverrides profile_only; profile_only.profile="kiosk";
    CHECK(ResolveLaunchConfig(global,HardwarePreset::FZ35S,{},profile_only).boot_rom==global.fz21s_rom);
    const auto fz35s = ResolveLaunchConfig(global,HardwarePreset::FZ35S);
    CHECK(fz35s.boot_rom == global.fz35s_rom && fz35s.profile == "fz35s");
    CHECK(fz35s.arcade_lightgun_crosshair && fz35s.nvram_path == "saves/battery.nvram");
    const auto kiosk = ResolveLaunchConfig(global,HardwarePreset::FZ21S);
    CHECK(kiosk.boot_rom == global.fz21s_rom && kiosk.profile == "kiosk");
    const auto debug = ResolveLaunchConfig(global,HardwarePreset::DevKit16MB);
    CHECK(debug.boot_rom == global.devkit_rom && debug.dbinfo == global.devkit_dbinfo && debug.ram_mib == 0);
    LaunchConfigOverrides hint; hint.boot_rom="advisory.rom"; hint.ram_mib=16; hint.pad_count=4; hint.diag_port=true;
    const auto advised = ResolveLaunchConfig(global,HardwarePreset::FZ35S,hint);
    CHECK(advised.boot_rom=="advisory.rom" && advised.ram_mib==16 && advised.pad_count==4);
    const auto resolved = ResolveLaunchConfig(global,HardwarePreset::FZ35S,hint,user);
    CHECK(resolved.boot_rom==*user.boot_rom && resolved.ram_mib==8 && resolved.pad_count==8);
    CHECK(!resolved.diag_port && !resolved.arcade_lightgun_crosshair && resolved.dbinfo.empty());
    CHECK(AsOverrides(resolved) == user);
    {
        const auto base = ResolveLaunchConfig(global, HardwarePreset::FZ35S);
        CHECK(DiffOverrides(base, base) == LaunchConfigOverrides{});
        auto changed = base;
        changed.boot_rom = "different.rom";
        changed.ram_mib = 8;
        changed.arcade_hires = true;
        changed.pad_count = 6;
        const auto diff = DiffOverrides(base, changed);
        CHECK(diff.boot_rom == "different.rom" && diff.ram_mib == 8 && diff.arcade_hires && diff.pad_count == 6);
        CHECK(!diff.preset && !diff.profile && !diff.disc_path && !diff.control_port_mode);
    }

    const auto dir = std::filesystem::temp_directory_path() / ("m2-frontend-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(dir);
    struct Cleanup { std::filesystem::path path; ~Cleanup() { std::error_code ec; std::filesystem::remove_all(path,ec); } } cleanup{dir};
    CHECK(SaveSettings(dir/"settings.json",global,error));
    CHECK(LoadSettings(dir/"settings.json",restored,error)); CHECK(restored==global);
    CHECK(SaveProfile(dir/"profile.json",user,error)); CHECK(LoadProfile(dir/"profile.json",decoded,error)); CHECK(decoded==user);
    CHECK(!LoadProfile(dir/"missing.json",decoded,error));
    const auto rom = dir/"rom";
    auto write_rom = [&](std::uint64_t size, const char* signature) {
        std::ofstream f(rom,std::ios::binary|std::ios::trunc); f<<signature; f.seekp(static_cast<std::streamoff>(size-1)); f.put(0);
    };
    write_rom(1024U*1024U, ""); CHECK(InspectBootRom(rom).classification == "Panasonic FZ-35S (1 MiB)");
    write_rom(2U*1024U*1024U, ""); CHECK(InspectBootRom(rom).classification == "Panasonic FZ-21S (2 MiB)");
    write_rom(1024U*1024U, "Debug ROM"); CHECK(InspectBootRom(rom).classification == "Debug / DevKit ROM");
    write_rom(1024U*1024U, "KONAMI"); CHECK(InspectBootRom(rom).classification == "Konami Arcade ROM");
    write_rom(64, "arbitrary custom firmware"); CHECK(InspectBootRom(rom).classification == "Custom Boot ROM"); CHECK(InspectBootRom(rom).readable);
    CHECK(!InspectBootRom(dir/"missing").readable);
    CHECK(!CreateBlankHardDiskImage(dir/"invalid",0,error)); CHECK(!std::filesystem::exists(dir/"invalid"));
    CHECK(CreateBlankHardDiskImage(dir/"hdd",1,error)); CHECK(std::filesystem::file_size(dir/"hdd")==1024U*1024U);
    CHECK(CreateBlankSuperDiskImage(dir/"floppy",error)); CHECK(std::filesystem::file_size(dir/"floppy")==1440U*1024U);
    CHECK(!CreateBlankSuperDiskImage(rom,error)); CHECK(std::filesystem::file_size(rom)==64);
    {
        std::ifstream f(dir/"floppy",std::ios::binary); const std::string zeros(std::istreambuf_iterator<char>(f),{});
        CHECK(zeros.find_first_not_of('\0')==zeros.npos);
    }
    { m2::Machine machine; CHECK(machine.LoadHardDisk(dir/"hdd",error)); CHECK(!machine.LoadFloppy(dir/"floppy",error)); }
    { m2::Machine machine; CHECK(machine.LoadFloppy(dir/"floppy",error)); }
    {
        user.boot_rom = "profile.rom"; user.startup_commands = {"profile-command"};
        CHECK(SaveProfile(dir/"profile.json",user,error));
        std::vector<std::string> argv_text={"m2emu","--rom","cli.rom","--config",(dir/"profile.json").string(),"--cmd","cli-command","--mouse"};
        std::vector<char*> argv; for (auto& s : argv_text) argv.push_back(s.data());
        std::vector<std::string> args;
        LaunchConfig expanded_config;std::filesystem::path loaded_profile;
        CHECK(ExpandConfigArguments(static_cast<int>(argv.size()),argv.data(),{},args,error,false,{}, {},&expanded_config,&loaded_profile));
        CHECK(loaded_profile==dir/"profile.json");
        CHECK(expanded_config.input_bindings==*user.input_bindings && expanded_config.crosshair==*user.crosshair);
        std::string last_rom; unsigned commands=0; bool profile_gun=false;
        for (std::size_t i=0;i<args.size();++i) {
            if (args[i]=="--rom" && i+1<args.size()) last_rom=args[i+1];
            if (args[i]=="--cmd") ++commands;
            if (args[i]=="--lightgun") profile_gun=true;
        }
        CHECK(last_rom=="cli.rom" && commands==1 && !profile_gun);
    }
    {
        std::vector<std::string> text={"m2emu","--cmd","--config","--rom","--mouse"};
        std::vector<char*> argv; for (auto& value : text) argv.push_back(value.data());
        std::vector<std::string> expanded;
        CHECK(ExpandConfigArguments(static_cast<int>(argv.size()),argv.data(),{},expanded,error));
        CHECK(expanded.back()=="--mouse");
    }
    return EXIT_SUCCESS;
}
