#include "library.h"
#include "m2/media/disc_image.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <regex>
#include <set>
#include <sstream>
namespace m2::frontend {
namespace {
std::string Lower(std::string s) { for (auto& c:s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
struct Hash {
    std::uint64_t value=14695981039346656037ULL;
    void Add(const std::string& s) { for (char raw:s) { const auto c=static_cast<unsigned char>(raw); value^=c; value*=1099511628211ULL; } value^=255; value*=1099511628211ULL; }
    std::string Hex() const { std::ostringstream s; s<<std::hex<<std::setfill('0')<<std::setw(16)<<value; return s.str(); }
};
bool Safe(const std::string& s) { return !s.empty() && s.size()<200 && std::all_of(s.begin(),s.end(),[](unsigned char c){ return std::isalnum(c)||c=='-'||c=='_'; }); }
std::string ProfileId(const std::string& name) {
    std::string slug; for (char raw:name) { const auto c=static_cast<unsigned char>(raw); if (slug.size()==60) break; slug+=std::isalnum(c)?static_cast<char>(std::tolower(c)):'-'; }
    Hash h; h.Add(name); return (slug.empty()?"profile":slug)+"-"+h.Hex();
}
std::string Trim(std::string s) { while (!s.empty() && (s.back()==' '||s.back()=='\0'||s.back()=='\r')) s.pop_back(); return s; }
bool Header(const std::filesystem::path& p, Hash& hash, MediaFingerprint& r) {
    std::ifstream f(p,std::ios::binary); if (!f) return false;
    std::error_code ec; const auto size=std::filesystem::file_size(p,ec); if (ec) return false;
    r.size_bytes+=size; hash.Add(std::to_string(size));
    std::string bytes(128*1024,'\0'); f.read(bytes.data(),static_cast<std::streamsize>(bytes.size())); bytes.resize(static_cast<std::size_t>(f.gcount()));
    if (f.bad()) return false;
    hash.Add(bytes);
    // Both cooked 2048-byte and raw 2352-byte sectors. Opera label is at byte 40.
    for (const std::size_t base : {std::size_t{0},std::size_t{16}}) {
        if (bytes.size()>base+72 && static_cast<unsigned char>(bytes[base])==1 &&
            std::all_of(bytes.begin()+static_cast<std::ptrdiff_t>(base+1),bytes.begin()+static_cast<std::ptrdiff_t>(base+6),[](unsigned char c){return c==0x5a;}))
            r.volume_label=Trim(bytes.substr(base+40,32));
    }
    for (const std::size_t sector : {std::size_t{2048},std::size_t{2352}}) {
        const auto offset=16*sector+(sector==2352?16:0);
        if (bytes.size()>offset+72 && bytes[offset]==1 && bytes.compare(offset+1,5,"CD001")==0) r.volume_label=Trim(bytes.substr(offset+40,32));
    }
    return true;
}
bool Store(const std::filesystem::path& dir, const std::string& id, const LaunchConfigOverrides& c, std::string& e) {
    if (!Safe(id)) { e="Invalid profile identifier"; return false; }
    std::error_code ec; std::filesystem::create_directories(dir,ec); if (ec) { e=ec.message(); return false; }
    return SaveProfile(dir/(id+".json"),c,e);
}
bool Remove(const std::filesystem::path& dir,const std::string& id,std::string& e) {
    if (!Safe(id)) { e="Invalid profile identifier"; return false; }
    std::error_code ec; std::filesystem::remove(dir/(id+".json"),ec); e=ec.message(); if (!ec) e.clear(); return !ec;
}
}
std::string CustomProfileId(const std::string& name) { return ProfileId(name); }
MediaFingerprint FingerprintMedia(const std::filesystem::path& path) {
    MediaFingerprint r; r.path=path; r.display_name=path.stem().string(); Hash h;
    std::error_code ec;
    if (std::filesystem::is_directory(path,ec)) {
        r.media_kind=MediaKind::Folder; h.Add("folder");
        std::vector<std::filesystem::path> files;
        for (std::filesystem::recursive_directory_iterator it(path,std::filesystem::directory_options::skip_permission_denied,ec),end; it!=end && !ec; it.increment(ec)) {
            if (it.depth()>=8) it.disable_recursion_pending();
            if (it->is_regular_file(ec)) files.push_back(it->path());
        }
        std::sort(files.begin(),files.end());
        for (const auto& file:files) { h.Add(file.lexically_relative(path).generic_string()); if (!Header(file,h,r)) { r.error="Cannot read "+file.string(); return r; } }
    } else {
        const auto ext=Lower(path.extension().string()); r.media_kind=ext==".zip"?MediaKind::ArcadeZip:MediaKind::Disc;
        h.Add(ext==".cue"||ext==".toc"?ext:"image");
        if (ext==".cue" || ext==".toc") {
            std::ifstream f(path); if (!f) { r.error="Cannot read "+path.string(); return r; }
            std::string line; std::set<std::filesystem::path> seen;
            const std::regex file(R"re((?:FILE|DATAFILE|AUDIOFILE)\s+(?:"([^"]+)"|(\S+)))re",std::regex::icase);
            while (std::getline(f,line)) {
                std::smatch match;
                if (std::regex_search(line,match,file)) {
                    const auto track=path.parent_path()/(match[1].matched?match[1].str():match[2].str());
                    line.replace(static_cast<std::size_t>(match.position()),static_cast<std::size_t>(match.length()),"FILE");
                    if (seen.insert(track).second) {
                        r.track_files.push_back(track);
                        if (!Header(track,h,r)) h.Add("unreadable-track");
                    }
                }
                const auto first=line.find_first_not_of(" \t\r"); if (first!=line.npos) h.Add(Trim(line.substr(first)));
            }
        } else if (!Header(path,h,r)) { r.error="Cannot read "+path.string(); return r; }
    }
    if (r.media_kind==MediaKind::Disc) {
        // The shared read-only media decoder exposes CHD and track data without
        // leaking platform headers into this library. Unsupported images retain
        // their readable-header fallback identity.
        m2::DiscImage disc; std::string error;
        if (disc.Load(path,error)) {
            h.Add(std::to_string(disc.SectorCount()));
            for (const auto& track:disc.Tracks()) {
                h.Add(std::to_string(track.number)+":"+std::to_string(track.audio)+":"+std::to_string(track.pregap_lba)+":"+std::to_string(track.index_lba));
            }
            std::array<m2::u8,m2::DiscImage::kSectorSize> sector{};
            for (m2::u32 lba=0;lba<32 && lba<disc.SectorCount();++lba) {
                if (!disc.ReadSector(lba,sector)) continue;
                const std::string bytes(reinterpret_cast<const char*>(sector.data()),sector.size()); h.Add(bytes);
                if (lba==0 && sector[0]==1 && std::all_of(sector.begin()+1,sector.begin()+6,[](auto c){return c==0x5a;})) r.volume_label=Trim(bytes.substr(40,32));
                if (sector[0]==1 && bytes.compare(1,5,"CD001")==0) r.volume_label=Trim(bytes.substr(40,32));
            }
        }
    }
    if (!r.volume_label.empty()) r.display_name=r.volume_label;
    r.fingerprint=h.Hex(); return r;
}
std::vector<MediaFingerprint> ScanLibraryDirectories(const std::vector<std::string>& dirs) {
    std::vector<MediaFingerprint> out; std::set<std::filesystem::path> seen;
    for (const auto& dir:dirs) {
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator it(dir,std::filesystem::directory_options::skip_permission_denied,ec),end; it!=end && !ec; it.increment(ec)) {
            if (it.depth()>=8) it.disable_recursion_pending();
            if (it->is_directory(ec)) {
                // A DevKit /remote root carries the OS in System.m2. List the root
                // itself and skip its contents, which are SDK files, not titles.
                std::error_code dir_ec;
                if (!std::filesystem::is_directory(it->path()/"System.m2",dir_ec)) continue;
                it.disable_recursion_pending();
                const auto canonical=std::filesystem::weakly_canonical(it->path(),dir_ec); if (dir_ec || !seen.insert(canonical).second) continue;
                auto media=FingerprintMedia(canonical); if (media.error.empty()) out.push_back(std::move(media));
                continue;
            }
            if (!it->is_regular_file(ec)) continue;
            const auto ext=Lower(it->path().extension().string());
            // BIN/IMG are track companions, never standalone scanner entries.
            // .image is the SDK's cooked Opera CD image (test.cdrom.image).
            if (ext!=".iso"&&ext!=".cue"&&ext!=".toc"&&ext!=".chd"&&ext!=".zip"&&ext!=".image") continue;
            const auto canonical=std::filesystem::weakly_canonical(it->path(),ec); if (ec || !seen.insert(canonical).second) continue;
            auto media=FingerprintMedia(canonical); if (media.error.empty()) out.push_back(std::move(media));
        }
    }
    // A cooked .iso data track named by a CUE/TOC is part of that disc, not a
    // separate title (BIN/IMG companions are already skipped by extension).
    std::set<std::filesystem::path> companions;
    for (const auto& media:out)
        for (const auto& track:media.track_files) {
            std::error_code ec; const auto canonical=std::filesystem::weakly_canonical(track,ec);
            if (!ec) companions.insert(canonical);
        }
    std::erase_if(out,[&](const auto& media){return companions.contains(media.path);});
    std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){return a.path<b.path;}); return out;
}
bool LoadTitleOverride(const std::filesystem::path& d,const std::string& id,LaunchConfigOverrides& c,std::string& e) { if (!Safe(id)) {e="Invalid title identifier";return false;} return LoadProfile(d/"titles"/(id+".json"),c,e); }
bool SaveTitleOverride(const std::filesystem::path& d,const std::string& id,const LaunchConfigOverrides& c,std::string& e) { return Store(d/"titles",id,c,e); }
bool DeleteTitleOverride(const std::filesystem::path& d,const std::string& id,std::string& e) { return Remove(d/"titles",id,e); }
bool SaveCustomProfile(const std::filesystem::path& d,const std::string& name,const LaunchConfigOverrides& c,std::string& e) {
    if (name.empty()) {e="Profile name is required";return false;}
    const auto id=ProfileId(name); if (!Store(d/"profiles",id,c,e)) return false;
    auto j=nlohmann::ordered_json::parse(Serialize(c)); j["name"]=name;
    std::ofstream f(d/"profiles"/(id+".json")); f<<j.dump(2)<<'\n'; f.close(); if (!f) {e="Cannot save profile";return false;} return true;
}
bool LoadCustomProfile(const std::filesystem::path& d,const std::string& id,LaunchConfigOverrides& c,std::string& e) { if (!Safe(id)) {e="Invalid profile identifier";return false;} return LoadProfile(d/"profiles"/(id+".json"),c,e); }
bool DeleteCustomProfile(const std::filesystem::path& d,const std::string& id,std::string& e) {return Remove(d/"profiles",id,e);}
std::vector<CustomProfile> ListCustomProfiles(const std::filesystem::path& d) {
    std::vector<CustomProfile> out; std::error_code ec;
    for (std::filesystem::directory_iterator it(d/"profiles",ec),end;it!=end&&!ec;it.increment(ec)) {
        if (it->path().extension()!=".json") continue;
        CustomProfile p; p.id=it->path().stem().string(); std::string e;
        if (!LoadCustomProfile(d,p.id,p.overrides,e)) continue;
        std::ifstream f(it->path()); const auto j=nlohmann::json::parse(f,nullptr,false);
        if (j.is_discarded() || !j.contains("name") || !j["name"].is_string()) continue;
        p.name=j["name"].get<std::string>(); out.push_back(std::move(p));
    }
    std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){return a.name<b.name;}); return out;
}
void ApplyIsolatedSavePaths(LaunchConfig& c,const std::filesystem::path& root,const std::string& id,bool isolate) {
    if (!isolate||!Safe(id)) return;
    const auto dir=root/id;
    const auto set=[&](std::string& field,const char* name){if(field.empty()) field=(dir/name).string();};
    if (c.preset==HardwarePreset::KonamiArcade) {set(c.eeprom_path,"eeprom.bin");set(c.timekeeper_path,"timekeeper.bin");}
    else {set(c.nvram_path,"nvram.bin"); if (!c.storage_card_rom_path.empty()) set(c.storage_card_path,"storage_card.bin"); if(c.preset==HardwarePreset::FZ35S) set(c.sram_path,"sram.bin");}
}
std::string HardDiskKey(const MediaFingerprint& media) {
    std::string key;
    for (const char raw:media.volume_label) {
        const auto c=static_cast<unsigned char>(raw);
        key+=std::isalnum(c)||c=='-'||c=='_'?static_cast<char>(c):'_';
    }
    if (key.empty() || Lower(key)=="cd-rom" || !Safe(key)) return media.fingerprint;
    return key;
}
std::filesystem::path DefaultMediaImagePath(const std::filesystem::path& root,const std::string& key,const std::string& media) {
    return root/(media=="superdisk"?"superdisks":"hard_disks")/(key+".img");
}
bool ProvideMediaImage(LaunchConfig& c,const std::filesystem::path& root,const std::string& key,const std::string& media,std::string& e) {
    if (media!="hard_disk" && media!="superdisk") { e="Unsupported media type"; return false; }
    auto& field=media=="superdisk"?c.superdisk_path:c.hard_disk_path;
    if (!field.empty()) return true;
    if (!Safe(key)) { e="Invalid media identifier"; return false; }
    const auto path=DefaultMediaImagePath(root,key,media);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(),ec);
    if (ec) { e=ec.message(); return false; }
    // 64 MiB matches the New IDE Hard Disk default; the file is written sparse.
    if (!std::filesystem::exists(path,ec) &&
        !(media=="superdisk"?CreateBlankSuperDiskImage(path,e):CreateBlankHardDiskImage(path,64,e))) return false;
    field=path.string(); return true;
}
bool ProvideHardDisk(LaunchConfig& c,const std::filesystem::path& root,const std::string& key,std::string& e) {
    return ProvideMediaImage(c,root,key,"hard_disk",e);
}
const char* PresetName(HardwarePreset p) {switch(p) {case HardwarePreset::FZ35S:return "FZ-35S";case HardwarePreset::FZ21S:return "FZ-21S";case HardwarePreset::DevKit16MB:return "DevKit 16 MB";case HardwarePreset::KonamiArcade:return "Konami";}return "Unknown";}
}
