#include "software_db.h"
#include "zip_rom.h"
#include "readiness.h"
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
    CHECK(vizhouse_by_name);
    media.path="Image.iso"; CHECK(!db.Match(media));
    media.fingerprint="d5d1e5dd57905a60";
    const auto* vizhouse_by_fingerprint=db.Match(media);
    CHECK(vizhouse_by_fingerprint && vizhouse_by_fingerprint==vizhouse_by_name);
    CHECK(vizhouse_by_fingerprint->recommended==vizhouse_by_name->recommended);
    CHECK(vizhouse_by_fingerprint->recommended.preset==HardwarePreset::FZ35S);
    CHECK(vizhouse_by_fingerprint->recommended.ram_mib==16);
    CHECK(vizhouse_by_fingerprint->recommended.control_port_mode==ControlPortMode::Mouse);
    media.fingerprint.clear();
    // Every known variation must resolve to a distinct catalog entry.
    {
        struct Case { const char* path; const char* label; };
        const Case cases[]={
            {"btltryst.zip",""},
            {"btltrysta.zip",""},
            {"Battle Tryst JAC.chd",""},
            {"Battle Tryst JAA.chd",""},
            {"Battle Tryst AAA.chd",""},
            {"btltryst_fz35_01.iso",""},
            {"heatof11.zip",""},
            {"Heat of Eleven 98 EAA.chd",""},
            {"World Soccer Championship JAA.chd",""},
            {"polystar.zip",""},
            {"Tobe Polystars JAA.chd",""},
            {"poly-wip4.iso",""},
            {"totlvice.zip",""},
            {"totlvicd.zip",""},
            {"totlvicu.zip",""},
            {"totlvica.zip",""},
            {"totlvicj.zip",""},
            {"Total Vice EBA.chd",""},
            {"Total Vice EAC.chd",""},
            {"Total Vice EAD.chd",""},
            {"Total Vice JAD.chd",""},
            {"Total Vice AAB.chd",""},
            {"Total Vice AAC.chd",""},
            {"Total Vice UAC.chd",""},
            {"evilngt.zip",""},
            {"Evil Night UBA.chd",""},
            {"Evil Night to Hell Night Conversion.chd",""},
            {"hellngt.zip",""},
            {"Hell Night EAA.chd",""},
            {"IB_RUNTIME.iso",""},
            {"IB_JOHN_RUNTIME2.iso",""},
            {"GMC 1.iso","GMC"},
            {"GMC 2.iso","GMC"},
            {"Pontiac.iso","Pontiac"},
            {"Pontiac 2.iso","Pontiac"},
        };
        std::set<const SoftwareEntry*> seen;
        for (const auto& c:cases) {
            MediaFingerprint m; m.path=c.path; m.volume_label=c.label;
            const auto* hit=db.Match(m);
            CHECK(hit);
            CHECK(seen.insert(hit).second);
            if (c.label[0] != '\0')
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
    GlobalSettings global;global.library_dirs={(dir/"romsets").string()};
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
    // bootroms/konami folder beside the library root.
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
    {
        // NVRAM defaults come from the set named by nvram_set, by MAME member name and size.
        const auto sets=dir/"nvsets";std::filesystem::create_directory(sets);
        Write(sets/"btltrysta.zip",Zip({{"m48t58y",Bytes(8192,0x44),true},{"93c46.7k",Bytes(64,0),false}}));
        Write(sets/"heatof11.zip",Zip({{"636a01.8q",Bytes(2*1024*1024,0x5a),true},{"93c46.7k",Bytes(128,0x55),false},{"dallas.5e",Bytes(8192,0x66),true}}));
        Write(sets/"hellngt.zip",Zip({{"m48t58y.u1",Bytes(4096,0),false}}));
        Bytes eeprom,timekeeper;
        CHECK(LoadKonamiNvramDefaults(sets/"heatof11.zip","heatof11",eeprom,timekeeper) && eeprom==Bytes(128,0x55) && timekeeper==Bytes(8192,0x66));
        CHECK(LoadKonamiNvramDefaults(sets/"btltrysta.zip","btltrysta",eeprom,timekeeper) && eeprom.empty() && timekeeper==Bytes(8192,0x44));
        CHECK(LoadKonamiNvramDefaults(sets/"hellngt.zip","hellngt",eeprom,timekeeper) && eeprom.empty() && timekeeper.empty());
        CHECK(!LoadKonamiNvramDefaults(sets/"missing.zip","missing",eeprom,timekeeper));
        // Merged MAME set: parent files at the root, the clone's in its own folder.
        Write(sets/"evilngt.zip",Zip({{"636a01.8q",Bytes(2*1024*1024,0x5a),true},{"810a03.16h",Bytes(4*1024*1024,0x01),true},
            {"93c46.7k",Bytes(128,0x71),false},{"m48t58y.9n",Bytes(8192,0x72),true},
            {"hellngt/93c46.7k",Bytes(128,0x81),false},{"hellngt/m48t58y.9n",Bytes(8192,0x82),true}}));
        CHECK(LoadKonamiNvramDefaults(sets/"evilngt.zip","evilngt",eeprom,timekeeper) && eeprom==Bytes(128,0x71) && timekeeper==Bytes(8192,0x72));
        CHECK(LoadKonamiNvramDefaults(sets/"evilngt.zip","hellngt",eeprom,timekeeper) && eeprom==Bytes(128,0x81) && timekeeper==Bytes(8192,0x82));
        CHECK(LoadKonamiNvramDefaults(sets/"evilngt.zip","heatof11",eeprom,timekeeper) && eeprom.empty() && timekeeper.empty());
        {
            Bytes boot,ymz;std::string error;
            CHECK(LoadBootRomAsset(sets/"evilngt.zip",boot,ymz,error) && boot==Bytes(2*1024*1024,0x5a) && ymz.size()==4*1024*1024);
        }
        GlobalSettings nv;nv.library_dirs={sets.string()};
        MediaFingerprint jaa;jaa.path=dir/"elsewhere"/"Battle Tryst JAA.cue";
        SoftwareEntry jaa_entry;jaa_entry.title="JAA";jaa_entry.arcade_rom_set="btltryst";jaa_entry.nvram_set="btltrysta";jaa_entry.recommended.preset=HardwarePreset::KonamiArcade;
        CHECK(ResolveMediaLaunchConfig(nv,jaa,&jaa_entry).nvram_defaults==(sets/"btltrysta.zip").string());
        CHECK(ResolveMediaLaunchConfig(nv,jaa,&jaa_entry).nvram_region.empty());
        jaa_entry.nvram_region="AAA";
        CHECK(ResolveMediaLaunchConfig(nv,jaa,&jaa_entry).nvram_region=="AAA");
        jaa_entry.nvram_set.clear();
        CHECK(ResolveMediaLaunchConfig(nv,jaa,&jaa_entry).nvram_defaults.empty());  // No MAME defaults: start blank.
        CHECK(ResolveMediaLaunchConfig(nv,jaa,&jaa_entry).nvram_region.empty());
        // A split hellngt.zip without usable images falls back to the merged parent.
        MediaFingerprint hell_disc;hell_disc.path=dir/"elsewhere"/"Hell Night EAA.cue";
        SoftwareEntry hell_nv;hell_nv.title="Hell NV";hell_nv.nvram_set="hellngt";hell_nv.recommended.preset=HardwarePreset::KonamiArcade;
        const auto hell_cfg=ResolveMediaLaunchConfig(nv,hell_disc,&hell_nv);
        CHECK(hell_cfg.nvram_defaults==(sets/"evilngt.zip").string() && hell_cfg.nvram_defaults_set=="hellngt");
        // Region rewrite keeps the rest of the image and any header sum consistent.
        const auto header=[](std::string_view id,std::string_view region,bool summed) {
            Bytes b(128,0x11);
            const std::string text=std::string(id)+std::string(3,'\0');
            for (std::size_t i=0;i<8;++i) b[i]=static_cast<std::uint8_t>(text[i]);
            b[8]=0x19;b[9]=0x98;
            for (std::size_t i=0;i<3;++i) b[10+i]=static_cast<std::uint8_t>(region[i]);
            b[13]=0;
            unsigned sum=0;for (std::size_t i=0;i<14;++i) sum+=b[i];
            b[14]=summed?static_cast<std::uint8_t>(sum>>8):0;b[15]=summed?static_cast<std::uint8_t>(sum):0;
            return b;
        };
        Bytes plain=header("GX636","JAC",false);SetKonamiNvramRegion(plain,"AAA");CHECK(plain==header("GX636","AAA",false));
        Bytes summed=header("GX703","EAA",true);SetKonamiNvramRegion(summed,"JAA");CHECK(summed==header("GX703","JAA",true));
        Bytes blank(128,0xff);SetKonamiNvramRegion(blank,"AAA");CHECK(blank==Bytes(128,0xff));
        MediaFingerprint heat_zip;heat_zip.path=sets/"heatof11.zip";heat_zip.media_kind=MediaKind::ArcadeZip;
        SoftwareEntry heat_set;heat_set.title="Heat Set";heat_set.nvram_set="heatof11";
        CHECK(ResolveMediaLaunchConfig({},heat_zip,&heat_set).nvram_defaults==heat_zip.path.string());
    }
    // Launching a partial set directly boots from a donor instead of itself.
    MediaFingerprint hell_zip;hell_zip.path=partial/"hellngt.zip";hell_zip.media_kind=MediaKind::ArcadeZip;
    SoftwareEntry hell_set;hell_set.title="Hell Set";hell_set.arcade_rom_set="hellngt";hell_set.recommended.preset=HardwarePreset::KonamiArcade;
    CHECK(ResolveMediaLaunchConfig(partial_global,hell_zip,&hell_set).boot_rom==(partial/"btltryst.zip").string());
    MediaFingerprint tryst_zip;tryst_zip.path=partial/"btltryst.zip";tryst_zip.media_kind=MediaKind::ArcadeZip;
    CHECK(ResolveMediaLaunchConfig({},tryst_zip,nullptr).boot_rom==tryst_zip.path.string());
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
        std::vector<std::string> input={"m2emulator","--rom",path.string()};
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
        std::vector<std::string> input={"m2emulator","--disc","example.iso","--config",(dir/"user.json").string(),"--ram","16"};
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
    {
        // DevKit launches pick up the SDK dbinfo that matches the debug ROM flavour.
        const auto sdk=dir/"sdk";std::filesystem::create_directory(sdk);
        Bytes info(72,0);info[0]=0xe3;info[1]=0x6c;info[2]=0xa3;info[3]=0xc8;info[7]=3;
        Write(sdk/"dbinfo.flash",info);Write(sdk/"dbinfo.16M",info);
        GlobalSettings devkit;devkit.devkit_rom=(sdk/"ROM.m2.flash.debug").string();
        CHECK(ResolveLaunchConfig(devkit,HardwarePreset::DevKit16MB).dbinfo==(sdk/"dbinfo.flash").string());
        devkit.devkit_rom=(sdk/"ROM.m2.16.debug").string();
        CHECK(ResolveLaunchConfig(devkit,HardwarePreset::DevKit16MB).dbinfo==(sdk/"dbinfo.16M").string());
        devkit.devkit_rom=(sdk/"ROM.m2.debug").string();
        CHECK(ResolveLaunchConfig(devkit,HardwarePreset::DevKit16MB).dbinfo.empty());
        devkit.devkit_dbinfo="explicit.dbinfo";
        CHECK(ResolveLaunchConfig(devkit,HardwarePreset::DevKit16MB).dbinfo=="explicit.dbinfo");
        Write(sdk/"dbinfo.8M",Bytes(72,0));devkit.devkit_dbinfo.clear();
        CHECK(ResolveLaunchConfig(devkit,HardwarePreset::DevKit16MB).dbinfo.empty());
    }
    {
        // Readiness: red when a part needed to start is missing, amber when a
        // part the software uses is missing, green otherwise.
        const auto rd=dir/"readiness";std::filesystem::create_directory(rd);
        Write(rd/"evilngt.zip",Zip({{"636a01.8q",Bytes(2*1024*1024,0x5a),false},{"810a03.16h",Bytes(4*1024*1024,1),false},{"93c46.7k",Bytes(128,0x71),false}}));
        Write(rd/"btltryst.zip",Zip({{"636a01.8q",Bytes(2*1024*1024,0x5a),false}}));
        SoftwareEntry evil;evil.title="Evil";evil.arcade_rom_set="evilngt";evil.nvram_set="evilngt";evil.sound_rom=true;evil.recommended.preset=HardwarePreset::KonamiArcade;
        LaunchConfig c;c.preset=HardwarePreset::KonamiArcade;
        CHECK(AssessReadiness(c,&evil).level==Readiness::Missing);  // No boot ROM, no NVRAM.
        c.boot_rom=(rd/"evilngt.zip").string();c.nvram_defaults=c.boot_rom;
        CHECK(AssessReadiness(c,&evil).level==Readiness::Ready);
        c.boot_rom=(rd/"btltryst.zip").string();
        const auto silent=AssessReadiness(c,&evil);
        CHECK(silent.level==Readiness::Limited && silent.missing.size()==1);  // Boots, but no YMZ280B ROM.
        Write(rd/"810a03.16h",Bytes(4*1024*1024,1));c.ymz_rom_path=(rd/"810a03.16h").string();
        CHECK(AssessReadiness(c,&evil).level==Readiness::Ready);
        c.nvram_defaults.clear();
        CHECK(AssessReadiness(c,&evil).level==Readiness::Missing);
        c.eeprom_path=(rd/"eeprom.bin").string();Write(rd/"eeprom.bin",Bytes(128,0xff));
        CHECK(AssessReadiness(c,&evil).level==Readiness::Missing);  // A blank save does not count.
        Bytes written(128,0xff);written[0]=0x47;Write(rd/"eeprom.bin",written);
        CHECK(AssessReadiness(c,&evil).level==Readiness::Ready);
        c.nvram_defaults=c.boot_rom;c.nvram_region="AAA";
        CHECK(AssessReadiness(c,&evil).automatic.size()==1);

        Write(rd/"fz35s.bin",Bytes(1024*1024,0));
        LaunchConfig fz;fz.preset=HardwarePreset::FZ35S;
        CHECK(AssessReadiness(fz,nullptr).level==Readiness::Missing);
        fz.boot_rom=(rd/"fz35s.bin").string();
        CHECK(AssessReadiness(fz,nullptr).level==Readiness::Unknown);
        SoftwareEntry kiosk;kiosk.title="Kiosk";kiosk.uses_media={"superdisk"};
        CHECK(AssessReadiness(fz,&kiosk).level==Readiness::Limited);
        fz.superdisk_path=(rd/"floppy.img").string();
        CHECK(AssessReadiness(fz,&kiosk).level==Readiness::Ready);
        SoftwareEntry dealer;dealer.title="Dealer";dealer.required_media="hard_disk";
        CHECK(AssessReadiness(fz,&dealer).level==Readiness::Limited);  // Boots, but needs a disk to work.
        fz.hard_disk_path=(rd/"disk.img").string();fz.superdisk_path.clear();
        CHECK(AssessReadiness(fz,&dealer).level==Readiness::Ready);
        SoftwareEntry card;card.title="Card";card.required_media="storage_card";
        CHECK(AssessReadiness(fz,&card).level==Readiness::Limited);
    }
    {
        const auto bad=dir/"bad_uses.json";
        {std::ofstream f(bad); f<<R"({"entries":[{"arcade_set":"a","title":"Bad Uses","uses_media":["floppy"]}]})";}
        SoftwareDatabase db;std::string error;
        CHECK(!db.Load(bad,error) && error.find("uses_media")!=std::string::npos);
    }
    std::cout<<"Frontend database and ZIP tests passed\n";
    return EXIT_SUCCESS;
}
