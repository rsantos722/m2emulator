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
    {
        // DevKit /remote roots, SDK .image discs, and CUE-referenced ISO tracks.
        const auto scan=dir/"scan";
        std::filesystem::create_directories(scan/"remote"/"System.m2"/"Boot");
        std::filesystem::create_directories(scan/"remote"/"Examples");
        std::filesystem::create_directories(scan/"plain");
        std::filesystem::create_directories(scan/"disc");
        const auto put=[](const std::filesystem::path& p,const std::string& data){std::ofstream f(p,std::ios::binary);f<<data;};
        put(scan/"remote"/"System.m2"/"Boot"/"kernel","k");
        put(scan/"remote"/"Examples"/"inner.iso",image);
        put(scan/"plain"/"notes.txt","x");
        put(scan/"sdk.image",image);
        put(scan/"disc"/"Game_T01.ISO",image);put(scan/"disc"/"Game_T02.wav","RIFF");
        put(scan/"disc"/"Game.cue","FILE \"Game_T01.ISO\" BINARY\n TRACK 01 MODE1/2048\n INDEX 01 00:00:00\n"
                                   "FILE \"Game_T02.wav\" WAVE\n TRACK 02 AUDIO\n INDEX 01 00:00:00\n");
        const auto found=ScanLibraryDirectories({scan.string()});
        CHECK(found.size()==3);
        CHECK(found[0].path.filename()=="Game.cue" && found[0].media_kind==MediaKind::Disc);
        CHECK(found[1].path.filename()=="remote" && found[1].media_kind==MediaKind::Folder);
        CHECK(found[2].path.filename()=="sdk.image" && found[2].media_kind==MediaKind::Disc && found[2].display_name=="TITLE");
    }
    {
        MediaFingerprint gmc;gmc.fingerprint="f00d";gmc.volume_label="GMC";
        CHECK(HardDiskKey(gmc)=="GMC");
        gmc.volume_label="CD-ROM";CHECK(HardDiskKey(gmc)=="f00d");
        gmc.volume_label="";CHECK(HardDiskKey(gmc)=="f00d");
        gmc.volume_label="A B/C";CHECK(HardDiskKey(gmc)=="A_B_C");
        LaunchConfig c;
        CHECK(ProvideHardDisk(c,dir/"saves","GMC",error));
        const auto disk=dir/"saves"/"hard_disks"/"GMC.img";
        CHECK(c.hard_disk_path==disk.string() && std::filesystem::file_size(disk)==64U*1024U*1024U);
        {std::ofstream f(disk,std::ios::binary|std::ios::in);f.put('Z');}
        LaunchConfig again;CHECK(ProvideHardDisk(again,dir/"saves","GMC",error));
        {std::ifstream f(disk,std::ios::binary);CHECK(f.get()=='Z');}  // An existing disk is never recreated.
        c.hard_disk_path="explicit.img";CHECK(ProvideHardDisk(c,dir/"saves","GMC",error)&&c.hard_disk_path=="explicit.img");
        LaunchConfig bad;CHECK(!ProvideHardDisk(bad,dir/"saves","../escape",error)&&bad.hard_disk_path.empty());
        LaunchConfig floppy;CHECK(ProvideMediaImage(floppy,dir/"saves","PONPON","superdisk",error));
        const auto sd=dir/"saves"/"superdisks"/"PONPON.img";
        CHECK(floppy.superdisk_path==sd.string() && floppy.hard_disk_path.empty() && std::filesystem::file_size(sd)==1474560U);
        CHECK(DefaultMediaImagePath(dir/"saves","PONPON","superdisk")==sd);
    }
    return 0;
}
