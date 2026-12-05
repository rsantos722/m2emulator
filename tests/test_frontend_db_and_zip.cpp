#include "software_db.h"
#include "zip_rom.h"
#include "konami.h"
#include <zlib.h>
#include <chrono>
#include <algorithm>
#include <iterator>
#include <fstream>
#include <iostream>
#include <set>
#include <cstdlib>
#define CHECK(c) do { if (!(c)) { std::cerr << __LINE__ << ": " #c "\n"; return EXIT_FAILURE; } } while (0)
namespace {
using Bytes=std::vector<std::uint8_t>;
void U16(Bytes& b,std::size_t n) { b.push_back(static_cast<std::uint8_t>(n)); b.push_back(static_cast<std::uint8_t>(n>>8)); }
void U32(Bytes& b,std::size_t n) { U16(b,n); U16(b,n>>16); }
struct File { std::string name; Bytes bytes; bool deflate=false; };
Bytes Zip(const std::vector<File>& files) {
    Bytes zip,dir;
    for (const auto& f:files) {
        Bytes data=f.bytes;
        if (f.deflate) {
            data.resize(compressBound(static_cast<uLong>(f.bytes.size())));
            z_stream stream{};
            stream.next_in=const_cast<Bytef*>(f.bytes.data()); stream.avail_in=static_cast<uInt>(f.bytes.size());
            stream.next_out=data.data(); stream.avail_out=static_cast<uInt>(data.size());
            if (deflateInit2(&stream,Z_DEFAULT_COMPRESSION,Z_DEFLATED,-MAX_WBITS,8,Z_DEFAULT_STRATEGY)!=Z_OK) std::abort();
            if (deflate(&stream,Z_FINISH)!=Z_STREAM_END) std::abort();
            data.resize(stream.total_out); deflateEnd(&stream);
        }
        const auto crc=crc32(0,f.bytes.data(),static_cast<uInt>(f.bytes.size()));
        const auto offset=zip.size();
        U32(zip,0x04034b50); U16(zip,20); U16(zip,0); U16(zip,f.deflate?8:0); U32(zip,0);
        U32(zip,crc); U32(zip,data.size()); U32(zip,f.bytes.size()); U16(zip,f.name.size()); U16(zip,0);
        zip.insert(zip.end(),f.name.begin(),f.name.end()); zip.insert(zip.end(),data.begin(),data.end());
        U32(dir,0x02014b50); U16(dir,20); U16(dir,20); U16(dir,0); U16(dir,f.deflate?8:0); U32(dir,0);
        U32(dir,crc); U32(dir,data.size()); U32(dir,f.bytes.size()); U16(dir,f.name.size());
        U16(dir,0); U16(dir,0); U16(dir,0); U16(dir,0); U32(dir,0); U32(dir,offset);
        dir.insert(dir.end(),f.name.begin(),f.name.end());
    }
    const auto offset=zip.size(); zip.insert(zip.end(),dir.begin(),dir.end());
    U32(zip,0x06054b50); U16(zip,0); U16(zip,0); U16(zip,files.size()); U16(zip,files.size()); U32(zip,dir.size()); U32(zip,offset); U16(zip,0);
    return zip;
}
void Write(const std::filesystem::path& p,const Bytes& bytes) { std::ofstream f(p,std::ios::binary); f.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())); }
}
int main() {
    using namespace m2::frontend;
    const auto dir=std::filesystem::temp_directory_path()/("m2-db-zip-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    struct Cleanup { std::filesystem::path p; ~Cleanup(){ std::error_code ec;std::filesystem::remove_all(p,ec); } } cleanup{dir};
    SoftwareDatabase db;std::string error;
    CHECK(db.Load(M2_TEST_SOFTWARE_DB,error)); CHECK(db.Size()>=39);
    MediaFingerprint media;media.path="IMSA World Championship Racing.iso"; media.volume_label="CD-ROM";
    const auto* imsa=db.Match(media); CHECK(imsa && imsa->recommended.ram_mib==16);
    media.path="unknown.iso"; CHECK(!db.Match(media));
    media.path="vizHouse.iso";
    const auto* vizhouse_by_name=db.Match(media);
    CHECK(vizhouse_by_name && vizhouse_by_name->title=="vizHouse (v1.01)");
    media.path="Image.iso"; CHECK(!db.Match(media));
    media.fingerprint="d5d1e5dd57905a60";
    const auto* vizhouse_by_fingerprint=db.Match(media);
    CHECK(vizhouse_by_fingerprint && vizhouse_by_fingerprint==vizhouse_by_name);
    CHECK(vizhouse_by_fingerprint->title==vizhouse_by_name->title);
    CHECK(vizhouse_by_fingerprint->recommended==vizhouse_by_name->recommended);
    CHECK(vizhouse_by_fingerprint->recommended.preset==HardwarePreset::FZ35S);
    CHECK(vizhouse_by_fingerprint->recommended.ram_mib==16);
    CHECK(vizhouse_by_fingerprint->recommended.control_port_mode==ControlPortMode::Mouse);
    media.fingerprint.clear();
    // Every known variation must resolve to a distinct, specific title.
    {
        struct Case { const char* path; const char* label; const char* expected; };
        const Case cases[]={
            {"btltryst.zip","","Battle Tryst (btltryst ROM Set)"},
            {"btltrysta.zip","","Battle Tryst (btltrysta ROM Set)"},
            {"Battle Tryst JAC.chd","","Battle Tryst (ver JAC / 636JAC02)"},
            {"Battle Tryst JAA.chd","","Battle Tryst (ver JAA / 636JAA02)"},
            {"Battle Tryst AAA.chd","","Battle Tryst (ver AAA / 636AAA02)"},
            {"btltryst_fz35_01.iso","","Battle Tryst (FZ-35S Prototype, btltryst_fz35_01)"},
            {"heatof11.zip","","Heat of Eleven '98 (heatof11 ROM Set)"},
            {"Heat of Eleven 98 EAA.chd","","Heat of Eleven '98 (ver EAA / 703EAA02)"},
            {"World Soccer Championship JAA.chd","","World Soccer Championship (ver JAA / 703JAA02)"},
            {"polystar.zip","","Tobe! Polystars (polystar ROM Set)"},
            {"Tobe Polystars JAA.chd","","Tobe! Polystars (ver JAA / 623JAA02)"},
            {"poly-wip4.iso","","Tobe! Polystars (FZ-35S Prototype, poly-wip4)"},
            {"totlvice.zip","","Total Vice (totlvice ROM Set)"},
            {"totlvicd.zip","","Total Vice (totlvicd ROM Set)"},
            {"totlvicu.zip","","Total Vice (totlvicu ROM Set)"},
            {"totlvica.zip","","Total Vice (totlvica ROM Set)"},
            {"totlvicj.zip","","Total Vice (totlvicj ROM Set)"},
            {"Total Vice EBA.chd","","Total Vice (ver EBA / 639EBA01)"},
            {"Total Vice EAC.chd","","Total Vice (ver EAC / 639EAC01)"},
            {"Total Vice EAD.chd","","Total Vice (ver EAD / 639EAD01)"},
            {"Total Vice JAD.chd","","Total Vice (ver JAD / 639JAD01)"},
            {"Total Vice AAB.chd","","Total Vice (ver AAB / 639AAB01)"},
            {"Total Vice AAC.chd","","Total Vice (ver AAC / 639AAC01)"},
            {"Total Vice UAC.chd","","Total Vice (ver UAC / 639UAC01)"},
            {"evilngt.zip","","Evil Night (evilngt ROM Set)"},
            {"Evil Night UBA.chd","","Evil Night (ver UBA / 810UBA02)"},
            {"Evil Night to Hell Night Conversion.chd","","Evil Night (Hell Night Conversion)"},
            {"hellngt.zip","","Hell Night (hellngt ROM Set)"},
            {"Hell Night EAA.chd","","Hell Night (ver EAA / 810EAA02)"},
            {"IB_RUNTIME.iso","","Ironblood (IB_RUNTIME)"},
            {"IB_JOHN_RUNTIME2.iso","","Ironblood (IB_JOHN_RUNTIME2)"},
            {"GMC 1.iso","GMC","GMC Dealership (Disc 1)"},
            {"GMC 2.iso","GMC","GMC Dealership (Disc 2)"},
            {"Pontiac.iso","Pontiac","Pontiac Dealership (Disc 1)"},
            {"Pontiac 2.iso","Pontiac","Pontiac Dealership (Disc 2)"},
        };
        std::set<std::string> seen;
        for (const auto& c:cases) {
            MediaFingerprint m; m.path=c.path; m.volume_label=c.label;
            const auto* hit=db.Match(m);
            CHECK(hit && hit->title==c.expected);
            CHECK(seen.insert(hit->title).second);
            if (hit->title.starts_with("GMC") || hit->title.starts_with("Pontiac"))
                CHECK(hit->required_media=="hard_disk");
        }
    }
    CHECK(db.Load(dir/"missing.json",error)); CHECK(db.Size()==0 && error.empty());
    const auto json=dir/"software_db.json";
    { std::ofstream f(json); f << R"({"entries":[
      {"volume_label":"Unique Disc","title":"Label","recommended":{"preset":"KonamiArcade","ram_mib":16,"arcade_hires":true,"arcade_dips":255,"control_port_mode":"Mouse","arcade_lightgun_crosshair":true}},
      {"arcade_set":"example","title":"Stem","arcade_rom_set":"polystar","required_media":"hard_disk","recommended":{"preset":"KonamiArcade"}},
      {"fingerprint":"abcd","title":"Fingerprint","recommended":{"preset":"DevKit16MB"}},
      {"volume_label":"Unique Disc","arcade_set":"combined","title":"Combined"}
    ]})"; }
    CHECK(db.Load(json,error));
    media.path="unmatched.iso";media.volume_label="unique DISC";
    const auto* label=db.Match(media);CHECK(label && label->title=="Label");
    LaunchConfigOverrides user;user.preset=HardwarePreset::FZ21S;user.ram_mib=8;user.arcade_hires=false;user.arcade_dips=0;user.control_port_mode=ControlPortMode::Pads;user.arcade_lightgun_crosshair=false;user.boot_rom="explicit.rom";
    auto profile_advice=label->recommended;profile_advice.profile="konami";
    CHECK(ResolveLaunchConfig({},HardwarePreset::FZ35S,profile_advice,user).profile=="kiosk");
    auto launch=ResolveMediaLaunchConfig({},media,label,user);
    CHECK(launch.preset==HardwarePreset::FZ21S && launch.ram_mib==8 && !launch.arcade_hires && launch.arcade_dips==0 && launch.control_port_mode==ControlPortMode::Pads && !launch.arcade_lightgun_crosshair && launch.boot_rom=="explicit.rom");
    media.path="combined.iso"; CHECK(db.Match(media)->title=="Combined");
    media.volume_label="different";CHECK(!db.Match(media));
    media.path="EXAMPLE.chd";CHECK(db.Match(media)->title=="Stem");CHECK(db.Match(media)->required_media=="hard_disk");
    GlobalSettings global;global.konami_roms_dir=(dir/"romsets").string();
    std::filesystem::create_directory(dir/"romsets");
    Write(dir/"romsets"/"polystar.zip",Zip({{"623b01.8q",Bytes(2*1024*1024,0x5a),false}}));
    launch=ResolveMediaLaunchConfig(global,media,db.Match(media));CHECK(launch.boot_rom==(dir/"romsets"/"polystar.zip").string());
    user.boot_rom="";launch=ResolveMediaLaunchConfig(global,media,db.Match(media),user);CHECK(launch.boot_rom.empty());
    LaunchConfigOverrides empty_rom;empty_rom.boot_rom="";
    launch=ResolveMediaLaunchConfig(global,media,db.Match(media),empty_rom);CHECK(launch.boot_rom==(dir/"romsets"/"polystar.zip").string());
    LaunchConfigOverrides explicit_rom;explicit_rom.boot_rom="explicit.rom";
    launch=ResolveMediaLaunchConfig(global,media,db.Match(media),explicit_rom);CHECK(launch.boot_rom=="explicit.rom");
    user.boot_rom="explicit.rom";launch=ResolveMediaLaunchConfig(global,media,db.Match(media),user);CHECK(launch.boot_rom=="explicit.rom");
    user.boot_rom.reset();
    // Unconfigured Konami media still discovers complete boot ROMs from a
    // bootroms/konami folder beside the library root or a configured folder.
    const auto library=dir/"library", partial=library/"partial";
    std::filesystem::create_directories(library/"software");
    std::filesystem::create_directories(library/"bootroms"/"konami");
    std::filesystem::create_directories(partial);
    Write(library/"bootroms"/"konami"/"heatof11.zip",Zip({{"636a01.8q",Bytes(2*1024*1024,0x5a),false}}));
    Write(partial/"hellngt.zip",Zip({{"m48t58y.u1",Bytes(4096,0),false}}));
    Write(partial/"btltryst.zip",Zip({{"636a01.8q",Bytes(2*1024*1024,0x5a),false}}));
    Write(partial/"totlvice.zip",Zip({{"623b01.8q",Bytes(2*1024*1024,0x5a),false}}));
    MediaFingerprint heat;heat.path=library/"software"/"Heat of Eleven 98 EAA.chd";
    SoftwareEntry heat_entry;heat_entry.title="Heat";heat_entry.arcade_rom_set="heatof11";heat_entry.recommended.preset=HardwarePreset::KonamiArcade;
    GlobalSettings discovered;discovered.library_dirs={library.string()};
    CHECK(ResolveMediaLaunchConfig(discovered,heat,&heat_entry).boot_rom==(library/"bootroms"/"konami"/"heatof11.zip").string());
    MediaFingerprint hell;hell.path=partial/"Hell Night EAA.chd";
    SoftwareEntry hell_entry;hell_entry.title="Hell";hell_entry.arcade_rom_set="hellngt";hell_entry.boot_rom_set="btltryst";hell_entry.recommended.preset=HardwarePreset::KonamiArcade;
    GlobalSettings partial_global;partial_global.library_dirs={partial.string()};
    CHECK(ResolveMediaLaunchConfig(partial_global,hell,&hell_entry).boot_rom==(partial/"btltryst.zip").string());
    MediaFingerprint poly;poly.path=partial/"Tobe Polystars JAA.chd";
    SoftwareEntry poly_entry;poly_entry.title="Poly";poly_entry.arcade_rom_set="polystar";poly_entry.recommended.preset=HardwarePreset::KonamiArcade;
    CHECK(ResolveMediaLaunchConfig(partial_global,poly,&poly_entry).boot_rom==(partial/"totlvice.zip").string());
    MediaFingerprint cold;cold.path=dir/"cold"/"Heat of Eleven 98 EAA.chd";
    CHECK(ResolveMediaLaunchConfig({},cold,&heat_entry).boot_rom.empty());
    media.fingerprint="ABCD";CHECK(db.Match(media)->title=="Fingerprint");
    CHECK(LoadSoftwareDatabase(dir).Size()==4);
    const auto exe=dir/"exe";std::filesystem::create_directory(exe);std::filesystem::copy_file(json,exe/"software_db.json");
    CHECK(LoadSoftwareDatabase(dir/"missing",exe).Size()==4);
    {std::ofstream f(json); f<<"{";} CHECK(!db.Load(json,error));CHECK(db.Size()==0 && !error.empty());
    {std::ofstream f(json); f<<R"({"entries":[{"arcade_set":"a","title":"Same Title"},{"arcade_set":"b","title":"same title"}]})";}
    CHECK(!db.Load(json,error));CHECK(db.Size()==0 && !error.empty());
    {std::ofstream f(json); f<<R"({"entries":[{"arcade_set":"a","title":""}]})";}
    CHECK(!db.Load(json,error));CHECK(db.Size()==0 && !error.empty());
    {std::ofstream f(json); f<<R"({"entries":[{"arcade_set":"a","title":"Bad Set","boot_rom_set":"../escape"}]})";}
    CHECK(!db.Load(json,error));CHECK(db.Size()==0 && !error.empty());
    {std::ofstream f(json); f<<R"({"entries":[{"arcade_set":"a","title":"Bad Media","required_media":"floppy"}]})";}
    CHECK(!db.Load(json,error));CHECK(db.Size()==0 && !error.empty());

    const auto path=dir/"test.ZIP";
    Bytes boot,ymz; const Bytes original={1,2,3,4,5};
    for (bool compressed:{false,true}) {
        Write(path,Zip({{"future.rom",original,compressed}}));
        CHECK(LoadBootRomAsset(path,boot,ymz,error));CHECK(boot==original && ymz.empty() && error.empty());
        CHECK(InspectBootRom(path).readable);
    }
    const Bytes konami(2*1024*1024,0x5a), samples(1024*1024,0x37);
    Write(path,Zip({{"623b01.8q",konami,true},{"639jaa02.bin",samples,true},{"93c46.7k",Bytes(128,0),false}}));
    CHECK(LoadBootRomAsset(path,boot,ymz,error));CHECK(boot==konami && ymz==samples);
    CHECK(InspectBootRom(path).classification=="ZIP Boot ROM + YMZ280B");
    { m2::MachineConfig config;config.profile=m2::HardwareProfile::KonamiArcade;m2::Machine machine(config);
      Write(dir/"override.rom",Bytes(8,0));CHECK(LoadYmzRom(machine,dir/"override.rom",ymz));
      CHECK(LoadYmzRom(machine,{},ymz));CHECK(!LoadYmzRom(machine,dir/"missing.rom",ymz)); }
    Write(path,Zip({{"636a01.8q",konami,true},{"810a03.16h",Bytes(4*1024*1024,7),true}}));
    CHECK(LoadBootRomAsset(path,boot,ymz,error));CHECK(boot==konami && ymz.size()==4*1024*1024);
    media.path=path;media.media_kind=MediaKind::ArcadeZip;CHECK(ResolveMediaLaunchConfig(global,media,nullptr).boot_rom==path.string());
    // No split/interleaved layout exists in MAME's Konami M2 driver. Ambiguous
    // generic multi-ROM sets must fail rather than silently concatenate lanes.
    Write(path,Zip({{"even.bin",original,false},{"odd.bin",original,true}}));CHECK(!LoadBootRomAsset(path,boot,ymz,error));CHECK(boot.empty() && ymz.empty());
    Write(path,Zip({{"m48t58y.u1",Bytes(4096,0),true}}));CHECK(!LoadBootRomAsset(path,boot,ymz,error));
    Write(path,Zip({{"93c46.7k",Bytes(128,0),false}}));CHECK(!LoadBootRomAsset(path,boot,ymz,error));
    Write(path,Zip({{"a.rom",original,false},{"a.rom",original,false}}));CHECK(!LoadBootRomAsset(path,boot,ymz,error));
    const auto good=Zip({{"test.rom",original,true}});
    for (const auto n:{std::size_t{0},std::size_t{12},good.size()-1}) {
        Write(path,Bytes(good.begin(),good.begin()+static_cast<std::ptrdiff_t>(n)));CHECK(!LoadBootRomAsset(path,boot,ymz,error));CHECK(!InspectBootRom(path).readable);
    }
    for (const auto offset:{std::size_t{6},std::size_t{8},std::size_t{18},std::size_t{38},good.size()-6}) {
        auto bad=good; bad[offset]^=0x80;Write(path,bad);CHECK(!LoadBootRomAsset(path,boot,ymz,error));CHECK(!error.empty());
    }
    Write(path,good);
    {
        std::vector<std::string> input={"m2emu","--rom",path.string()};
        std::vector<char*> argv;for(auto& arg:input) argv.push_back(arg.data());
        std::vector<std::string> expanded;
        CHECK(ExpandConfigArguments(static_cast<int>(argv.size()),argv.data(),{},expanded,error));
        const auto profile=std::find(expanded.begin(),expanded.end(),"--profile");
        CHECK(profile!=expanded.end() && *std::next(profile)=="konami");
    }
    {
        // A DB recommendation is expanded before explicit flags and profile
        // overrides, including false/zero values and different hardware.
        { std::ofstream f(json); f<<R"({"entries":[{"arcade_set":"example","title":"Example","recommended":{"preset":"KonamiArcade","ram_mib":16,"arcade_dips":254}}]})"; }
        LaunchConfigOverrides overrides;overrides.preset=HardwarePreset::FZ35S; overrides.ram_mib=8;overrides.arcade_dips=255;
        CHECK(SaveProfile(dir/"user.json",overrides,error));
        std::vector<std::string> input={"m2emu","--disc","example.iso","--config",(dir/"user.json").string(),"--ram","16"};
        std::vector<char*> argv;for(auto& arg:input) argv.push_back(arg.data());
        std::vector<std::string> expanded;
        CHECK(ExpandConfigArguments(static_cast<int>(argv.size()),argv.data(),{},expanded,error,false,dir));
        const auto profile=std::find(expanded.begin(),expanded.end(),"--profile");
        CHECK(profile!=expanded.end() && *std::next(profile)=="fz35s");
        CHECK(std::find(expanded.begin(),expanded.end(),"--arcade-dips")==expanded.end());
        std::string last_ram;
        for(std::size_t n=0;n+1<expanded.size();++n) if(expanded[n]=="--ram") last_ram=expanded[n+1];
        CHECK(last_ram=="16");
    }
    Write(dir/"raw.flash",original);CHECK(LoadBootRomAsset(dir/"raw.flash",boot,ymz,error));CHECK(boot==original && ymz.empty());
    CHECK(!LoadBootRomAsset(dir/"missing.bin",boot,ymz,error));
    std::cout<<"Frontend database and ZIP tests passed\n";
    return EXIT_SUCCESS;
}
