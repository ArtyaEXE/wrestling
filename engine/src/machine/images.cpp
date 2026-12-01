#include "machine/images.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace wwf::machine {

namespace {

uint16_t rd16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t rd32(const uint8_t *p) { return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16) | static_cast<uint32_t>(p[3]) << 24; }

std::string upper(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// The file in dir whose name matches case-insensitively (the source comes from DOS).
std::string find_file(const std::string &dir, const std::string &name)
{
    std::error_code ec;
    const std::string want = upper(name);
    for (const auto &e : std::filesystem::directory_iterator(dir, ec))
        if (upper(e.path().filename().string()) == want) return e.path().string();
    return {};
}

bool read_all(const std::string &path, std::vector<uint8_t> &out)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    out.resize(static_cast<size_t>(f.tellg()));
    f.seekg(0);
    return static_cast<bool>(f.read(reinterpret_cast<char *>(out.data()), static_cast<std::streamsize>(out.size())));
}

}  // namespace

ImageRom::~ImageRom()
{
    for (Lib *l : libs_) delete l;
}

// .IMG (Midway's image library): a 28-byte header (image count, palette count with 3 built-in ones not stored, the
// offset of the image records, a version - 0 for the old layout), the image records there (50 bytes, 42 in version
// 0: name, then width / height / palette index / pixel offset), the palette records right after them (26 bytes; byte
// 11 = bits per pixel the ROM builder packed to). Pixels: a byte each, rows padded to 4 bytes.
// .BDD (background pieces): a count line, then per piece a line "index width height palette" and its pixel bytes.
bool ImageRom::load_lib(const std::string &path, bool bdd, Lib &lib, std::string &error)
{
    if (!read_all(path, lib.data)) {
        error = path + ": cannot read";
        return false;
    }
    const auto &d = lib.data;
    if (bdd) {
        size_t pos = 0;
        auto line = [&](std::string &out) {
            out.clear();
            while (pos < d.size() && d[pos] != '\n') out += static_cast<char>(d[pos++]);
            if (pos >= d.size()) return false;
            pos++;
            return true;
        };
        std::string l;
        int count = 0;
        if (!line(l) || std::sscanf(l.c_str(), "%d", &count) != 1 || count <= 0 || count > 4096) {
            error = path + ": bad header";
            return false;
        }
        for (int i = 0; i < count; i++) {
            unsigned idx;
            int w, h;
            if (!line(l) || std::sscanf(l.c_str(), "%x %d %d", &idx, &w, &h) != 3 || w <= 0 || h <= 0 ||
                pos + static_cast<size_t>(w) * h > d.size()) {
                error = path + ": bad piece " + std::to_string(i);
                return false;
            }
            lib.entries.push_back({w, h, w, 0xFF, pos});
            pos += static_cast<size_t>(w) * h;
        }
        return true;
    }
    if (d.size() < 28) return true;  // empty libraries exist (nothing is drawn from them)
    const int nimg = rd16(&d[0]);
    const int npal = std::max(0, rd16(&d[2]) - 3);
    const size_t oset = rd32(&d[4]);
    const int version = rd16(&d[8]);
    const size_t recsize = version == 0 ? 42 : 50;
    const size_t palrec = oset + static_cast<size_t>(nimg) * recsize;
    if (oset > d.size() || palrec + static_cast<size_t>(npal) * 26 > d.size()) {
        error = path + ": records out of the file";
        return false;
    }
    std::vector<uint8_t> bits(npal);
    for (int p = 0; p < npal; p++) bits[p] = d[palrec + static_cast<size_t>(p) * 26 + 11];
    for (int i = 0; i < nimg; i++) {
        const uint8_t *r = &d[oset + static_cast<size_t>(i) * recsize];
        int w, h, pal;
        size_t off;
        if (version == 0) {
            w = rd16(r + 20);
            h = rd16(r + 22);
            pal = rd16(r + 24);
            off = rd32(r + 26);
        } else {
            w = rd16(r + 22);
            h = rd16(r + 24);
            pal = rd16(r + 26);
            off = rd32(r + 28);
        }
        const int stride = (w + 3) & ~3;
        uint8_t mask = 0xFF;
        if (pal >= 3 && pal - 3 < npal) {
            const int b = bits[pal - 3];
            if (b > 0 && b < 8) mask = static_cast<uint8_t>((1u << b) - 1);
        }
        if (off + static_cast<size_t>(stride) * h > oset) {
            error = path + ": image " + std::to_string(i) + " pixels out of bounds";
            return false;
        }
        lib.entries.push_back({w, h, stride, mask, off});
    }
    return true;
}

bool ImageRom::load(const std::string &gen_dir, const std::string &img_dir, std::string &error)
{
    std::ifstream f(gen_dir + "/imgrom.txt");
    if (!f) {
        error = gen_dir + "/imgrom.txt: cannot read";
        return false;
    }
    std::map<std::string, Lib *> by_name;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        std::string sag_s, lib_name, name;
        int w, h, index;
        if (!(in >> sag_s >> w >> h >> lib_name >> index >> name)) continue;
        const bool bdd = upper(lib_name).size() > 4 && upper(lib_name).substr(upper(lib_name).size() - 4) == ".BDD";
        auto it = by_name.find(upper(lib_name));
        Lib *lib = nullptr;
        if (it == by_name.end()) {
            const std::string path = find_file(img_dir, lib_name);
            lib = new Lib;
            libs_.push_back(lib);
            if (path.empty() || !load_lib(path, bdd, *lib, error)) lib->entries.clear();  // missing: nothing drawn
            by_name[upper(lib_name)] = lib;
        } else {
            lib = it->second;
        }
        if (index < 0 || index >= static_cast<int>(lib->entries.size())) continue;
        const auto &e = lib->entries[index];
        Image im;
        im.sag = static_cast<uint32_t>(std::stoul(sag_s, nullptr, 16));
        im.width = e.width;
        im.height = e.height;
        im.stride = e.stride;
        im.mask = e.mask;
        im.pixels = lib->data.data() + e.offset;
        im.name = name;
        im.background = bdd;
        images_.push_back(std::move(im));
    }
    std::stable_sort(images_.begin(), images_.end(), [](const Image &a, const Image &b) { return a.sag < b.sag; });
    error.clear();
    return true;
}

const Image *ImageRom::find(uint32_t sag) const
{
    auto it = std::upper_bound(images_.begin(), images_.end(), sag,
                               [](uint32_t s, const Image &im) { return s < im.sag; });
    if (it == images_.begin()) return nullptr;
    const Image &im = *(it - 1);
    if (sag - im.sag >= static_cast<uint32_t>(im.width) * im.height * 8u) return nullptr;
    return &im;
}

}  // namespace wwf::machine
