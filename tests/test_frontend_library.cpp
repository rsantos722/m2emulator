#include "library.h"
#include <chrono>
#include <fstream>
#include <iostream>
#define CHECK(c) do { if(!(c)) {std::cerr<<__LINE__<<": " #c "\n";return 1;} } while(0)
int main(int argc,char** argv) {
    using namespace m2::frontend;
    if(argc>1) { for(int i=1;i<argc;++i) {auto r=FingerprintMedia(argv[i]);CHECK(r.error.empty());std::cout<<r.fingerprint<<" "<<r.size_bytes<<" "<<r.display_name<<"\n";}return 0; }
    const auto dir=std::filesystem::temp_directory_path()/("m2-library-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    struct Cleanup {std::filesystem::path p;~Cleanup(){std::error_code e;std::filesystem::remove_all(p,e);}} cleanup{dir};
    GlobalSettings g,loaded;g.library_dirs={"one","two"};g.isolate_saves_per_title=false;std::string error;
    CHECK(SaveSettings(dir/"settings.json",g,error));CHECK(LoadSettings(dir/"settings.json",loaded,error));CHECK(g==loaded);
    CHECK(Deserialize("{}",loaded,error));CHECK(loaded.library_dirs.empty()&&loaded.isolate_saves_per_title);
    std::string image(65536,'\0');image.replace(32769,5,"CD001");image.replace(32808,5,"TITLE");image[32768]=1;image[34816]=static_cast<char>(255);image.replace(34817,5,"CD001");
    const auto write=[&](const char* name,const std::string& data){std::ofstream f(dir/name,std::ios::binary);f<<data;};
    write("test.iso",image);write("track.bin",image);write("track.img",image);
    write("test.cue","FILE \"track.bin\" BINARY\n TRACK 01 MODE1/2048\n INDEX 01 00:00:00\n");
    write("test.toc","CD_ROM\nTRACK MODE1\nDATAFILE \"track.img\" 0\n");
    for(const char* file:{"test.iso","test.cue","test.toc"}) {const auto a=FingerprintMedia(dir/file);CHECK(a.error.empty());CHECK(a.fingerprint==FingerprintMedia(dir/file).fingerprint);CHECK(a.display_name=="TITLE");CHECK(a.size_bytes==65536);}
    const auto id=FingerprintMedia(dir/"test.cue").fingerprint;
    write("test.cue","FILE \"track.bin\" BINARY\n TRACK 01 MODE1/2048\n INDEX 01 00:00:01\n");CHECK(id!=FingerprintMedia(dir/"test.cue").fingerprint);
    CHECK(ScanLibraryDirectories({dir.string(),dir.string()}).size()==3);
    write("unknown.iso","unknown");CHECK(!FingerprintMedia(dir/"unknown.iso").fingerprint.empty());CHECK(!FingerprintMedia(dir/"missing.iso").error.empty());
    LaunchConfigOverrides o,read;o.preset=HardwarePreset::DevKit16MB;o.remote_dir="remote";o.startup_commands=std::vector<std::string>{"launch app"};
    CHECK(SaveTitleOverride(dir,id,o,error));CHECK(LoadTitleOverride(dir,id,read,error));CHECK(o==read);CHECK(DeleteTitleOverride(dir,id,error));CHECK(!LoadTitleOverride(dir,id,read,error));
    CHECK(!SaveTitleOverride(dir,"../escape",o,error));
    CHECK(SaveCustomProfile(dir,"Development / Homebrew",o,error));auto profiles=ListCustomProfiles(dir);CHECK(profiles.size()==1);CHECK(profiles[0].name=="Development / Homebrew");CHECK(profiles[0].overrides==o);
    CHECK(LoadCustomProfile(dir,profiles[0].id,read,error));CHECK(read==o);CHECK(SaveCustomProfile(dir,profiles[0].name,o,error));CHECK(ListCustomProfiles(dir).size()==1);CHECK(DeleteCustomProfile(dir,profiles[0].id,error));CHECK(ListCustomProfiles(dir).empty());
    for(auto preset:{HardwarePreset::FZ35S,HardwarePreset::FZ21S,HardwarePreset::DevKit16MB,HardwarePreset::KonamiArcade}) {
        LaunchConfig c;c.preset=preset;ApplyIsolatedSavePaths(c,dir,id,false);CHECK(c.nvram_path.empty());ApplyIsolatedSavePaths(c,dir,id,true);
        if(preset==HardwarePreset::KonamiArcade){CHECK(c.nvram_path.empty()&&c.sram_path.empty());CHECK(c.eeprom_path==(dir/id/"eeprom.bin").string());CHECK(!c.timekeeper_path.empty());}
        else {CHECK(c.nvram_path==(dir/id/"nvram.bin").string());CHECK(c.sram_path.empty()==(preset!=HardwarePreset::FZ35S));CHECK(c.storage_card_path.empty());c.storage_card_rom_path="card.rom";ApplyIsolatedSavePaths(c,dir,id,true);CHECK(!c.storage_card_path.empty());}
        c.nvram_path="explicit";c.eeprom_path="explicit";c.sram_path="explicit";ApplyIsolatedSavePaths(c,dir,id,true);CHECK(c.nvram_path=="explicit"&&c.eeprom_path=="explicit"&&c.sram_path=="explicit");
    }
    CHECK(FingerprintMedia(dir).media_kind==MediaKind::Folder);
    return 0;
}
