#include "zip_rom.h"
#include "m2/media/boot_rom.h"
#include <zlib.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>
#include <set>
namespace m2::frontend {
namespace {
using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t MiB = 1024 * 1024;
std::string Lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
struct Archive {
    Bytes bytes;
    void Check(std::size_t offset, std::size_t size) const {
        if (offset > bytes.size() || size > bytes.size() - offset) throw std::runtime_error("Truncated ZIP archive");
    }
    std::uint16_t U16(std::size_t p) const { Check(p,2); return static_cast<std::uint16_t>(bytes[p] | (bytes[p+1] << 8)); }
    std::uint32_t U32(std::size_t p) const { return U16(p) | (static_cast<std::uint32_t>(U16(p+2)) << 16); }
    std::string Name(std::size_t p, std::size_t n) const { Check(p,n); return std::string(reinterpret_cast<const char*>(bytes.data()+p),n); }
};
// MAME merged sets keep the parent's ROMs at the root and each clone's own
// files in a folder named after the clone, so a member is its lowercase file
// name plus that folder ("" at the root).
struct Member { std::string folder, name; Bytes bytes; };
std::vector<Member> ReadZip(const std::filesystem::path& path) {
    Archive a;
    std::ifstream f(path,std::ios::binary | std::ios::ate);
    const auto length=f.tellg();
    if (!f || length<22 || length>128*static_cast<std::streamoff>(MiB)) throw std::runtime_error("Invalid ZIP size (maximum 128 MiB)");
    a.bytes.resize(static_cast<std::size_t>(length)); f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(a.bytes.data()),length)) throw std::runtime_error("Cannot read ZIP archive");
    std::size_t end=a.bytes.size()-22;
    const auto first=a.bytes.size()>65557 ? a.bytes.size()-65557 : 0;
    for (;;) {
        if (a.U32(end)==0x06054b50 && end+22+a.U16(end+20)==a.bytes.size()) break;
        if (end==first) throw std::runtime_error("Missing ZIP central directory");
        --end;
    }
    const auto count=a.U16(end+10);
    if (a.U16(end+4)!=0 || a.U16(end+6)!=0 || a.U16(end+8)!=count || count==65535 || count>4096)
        throw std::runtime_error("Multi-disk/ZIP64 archives are unsupported");
    const std::size_t directory=a.U32(end+16), directory_size=a.U32(end+12);
    a.Check(directory,directory_size);
    if (directory>end || directory_size!=end-directory) throw std::runtime_error("Invalid ZIP directory bounds");
    std::size_t p=directory, total=0;
    std::set<std::string> names;
    std::vector<Member> members;
    for (unsigned i=0;i<count;++i) {
        a.Check(p,46);
        if (a.U32(p)!=0x02014b50) throw std::runtime_error("Invalid ZIP directory entry");
        const auto flags=a.U16(p+8), method=a.U16(p+10);
        const auto crc=a.U32(p+16), compressed=a.U32(p+20), size=a.U32(p+24);
        const auto n=a.U16(p+28), extra=a.U16(p+30), comment=a.U16(p+32);
        const std::size_t local=a.U32(p+42);
        const auto name=a.Name(p+46,n);
        const std::size_t next=p+46+n+extra+comment;
        if (next> end || a.U16(p+34)!=0 || (flags & ~0x080eU)!=0 || (method!=0 && method!=8) || size>16*MiB || compressed>32*MiB || total+size>64*MiB)
            throw std::runtime_error("Unsupported or oversized ZIP member");
        total+=size;
        a.Check(local,30);
        if (local>=directory || a.U32(local)!=0x04034b50 || a.U16(local+6)!=flags || a.U16(local+8)!=method || a.U16(local+26)!=n || a.Name(local+30,n)!=name)
            throw std::runtime_error("Invalid ZIP local header");
        if ((flags & 8)==0 && (a.U32(local+14)!=crc || a.U32(local+18)!=compressed || a.U32(local+22)!=size))
            throw std::runtime_error("ZIP member metadata mismatch");
        const auto data=local+30+n+a.U16(local+28);
        a.Check(data,compressed);
        if (data>directory || compressed>directory-data) throw std::runtime_error("Invalid ZIP member bounds");
        const auto member_path=std::filesystem::path(name);
        const auto base=Lower(member_path.filename().string());
        const auto folder=Lower(member_path.parent_path().generic_string());
        if (!base.empty()) {
            if (!names.insert(folder+"/"+base).second) throw std::runtime_error("Duplicate ZIP ROM member");
            Bytes output(static_cast<std::size_t>(size)+1); // room to detect excess inflate output, including empty members
            if (method==0) {
                if (compressed!=size) throw std::runtime_error("Invalid stored ZIP member");
                std::copy_n(a.bytes.data()+data,size,output.data());
            } else {
                z_stream stream{};
                stream.next_in=a.bytes.data()+data; stream.avail_in=compressed;
                stream.next_out=output.data(); stream.avail_out=size+1;
                if (inflateInit2(&stream,-MAX_WBITS)!=Z_OK) throw std::runtime_error("Cannot initialize ZIP decoder");
                const auto status=inflate(&stream,Z_FINISH);
                const bool valid=status==Z_STREAM_END && stream.total_out==size && stream.total_in==compressed;
                inflateEnd(&stream);
                if (!valid) throw std::runtime_error("Invalid DEFLATE data");
            }
            output.resize(size);
            if (crc32(0,output.data(),size)!=crc) throw std::runtime_error("ZIP CRC mismatch");
            members.push_back({folder,base,std::move(output)});
        }
        p=next;
    }
    if (p!=end) throw std::runtime_error("ZIP directory size mismatch");
    return members;
}
}
bool LoadBootRomAsset(const std::filesystem::path& path, Bytes& boot, Bytes& ymz, std::string& error) {
    boot.clear(); ymz.clear(); error.clear();
    if (Lower(path.extension().string())!=".zip") {
        auto result=m2::LoadBootRomFile(path); error=std::move(result.error); boot=std::move(result.bytes); return result.ok;
    }
    try {
        auto members=ReadZip(path);
        // Clone folders in a merged set hold only that clone's NVRAM.
        std::erase_if(members,[](const Member& m){return !m.folder.empty();});
        const Member* selected=nullptr;
        for (const auto& m : members) {
            if (m.name=="623b01.8q" || m.name=="636a01.8q") {
                if (selected || m.bytes.size()!=2*MiB) throw std::runtime_error("Invalid or ambiguous Konami boot ROM");
                selected=&m;
            }
            if (m.name=="639jaa02.bin" || m.name=="810a03.16h") {
                const auto expected=m.name=="639jaa02.bin"?MiB:4*MiB;
                if (!ymz.empty() || m.bytes.size()!=expected) throw std::runtime_error("Invalid or ambiguous YMZ280B ROM");
                ymz=m.bytes;
            }
        }
        // MAME Konami boot regions use ROM_LOAD16_WORD: the dump is already
        // contiguous, with no byte swapping or interleaving required.
        if (!selected) {
            for (const auto& m : members) {
                if (m.name=="639jaa02.bin" || m.name=="810a03.16h" || m.name.find("93c46")!=std::string::npos ||
                    m.name.find("m48t58")!=std::string::npos || m.name=="dallas.5e" || m.name.ends_with(".txt")) continue;
                if (m.bytes.empty() || m.bytes.size()>2*MiB) continue;
                if (selected) throw std::runtime_error("Ambiguous ZIP boot ROM; use a single-ROM archive");
                selected=&m;
            }
        }
        if (!selected) throw std::runtime_error("ZIP contains no boot ROM (clone sets may require a complete parent set)");
        boot=selected->bytes; return true;
    } catch (const std::exception& e) { boot.clear(); ymz.clear(); error=e.what(); return false; }
}
bool LoadKonamiNvramDefaults(const std::filesystem::path& path,const std::string& set,
                             std::vector<std::uint8_t>& eeprom,std::vector<std::uint8_t>& timekeeper) {
    eeprom.clear(); timekeeper.clear();
    try {
        const auto members=ReadZip(path);
        // The set's own folder in a merged parent set, else the root of the set's own ZIP.
        const auto wanted=Lower(set);
        const bool merged=!wanted.empty() && std::any_of(members.begin(),members.end(),[&](const Member& m){return m.folder==wanted;});
        if (!merged && !wanted.empty() && Lower(path.stem().string())!=wanted) return true;
        for (const auto& m : members) {
            if (m.folder!=(merged?wanted:std::string{})) continue;
            // MAME member names: 93c46.7k; m48t58, m48t58y, m48t58y.9n, dallas.5e.
            if (m.name.find("93c46")!=std::string::npos && m.bytes.size()==128) eeprom=m.bytes;
            else if ((m.name.find("m48t58")!=std::string::npos || m.name=="dallas.5e") && m.bytes.size()==8192) timekeeper=m.bytes;
        }
        return true;
    } catch (const std::exception&) { eeprom.clear(); timekeeper.clear(); return false; }
}
void SetKonamiNvramRegion(std::vector<std::uint8_t>& image,const std::string& region) {
    if (region.size()!=3 || image.size()<16 || image[0]!='G' || (image[1]!='X' && image[1]!='Q')) return;
    const auto header_sum=[&] {
        unsigned sum=0;
        for (std::size_t i=0;i<14;++i) sum+=image[i];
        return sum&0xffffU;
    };
    const bool summed=((unsigned(image[14])<<8)|image[15])==header_sum() && header_sum()!=0;
    for (std::size_t i=0;i<3;++i) image[10+i]=static_cast<std::uint8_t>(region[i]);
    if (summed) { const auto sum=header_sum(); image[14]=static_cast<std::uint8_t>(sum>>8); image[15]=static_cast<std::uint8_t>(sum); }
}
}
