#include "gt4r/disc/program_file.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace gt4r {

namespace {

u16 le16(const Bytes& d, size_t o) { return u16(u16(d[o]) | u16(u16(d[o + 1]) << 8)); }
u32 le32(const Bytes& d, size_t o) { return u32(d[o]) | (u32(d[o + 1]) << 8) | (u32(d[o + 2]) << 16) | (u32(d[o + 3]) << 24); }

constexpr u32 kPtLoad = 1;
constexpr u16 kMachineMips = 8;
constexpr size_t kMaxImage = size_t(64) << 20; // a program of the discs is 6 MB: a bigger spread is a damaged header

std::string hex(const Bytes& d, size_t n) {
    std::string s;
    for (size_t i = 0; i < n && i < d.size(); ++i) {
        char buf[4];
        std::snprintf(buf, sizeof buf, "%02X", unsigned(d[i]));
        s += buf;
    }
    return s;
}

} // namespace

bool is_elf(const Bytes& file) { return file.size() >= 52 && file[0] == 0x7F && file[1] == 'E' && file[2] == 'L' && file[3] == 'F'; }

FlatProgram flatten_elf(const Bytes& file) {
    if (!is_elf(file)) throw FormatError("the program is not an ELF file (it starts " + hex(file, 8) + ")");
    if (file[4] != 1 || file[5] != 1) throw FormatError("the program's ELF is not 32-bit little endian (" + hex(file, 8) + ")");
    if (le16(file, 0x12) != kMachineMips) throw FormatError("the program's ELF is not for a MIPS processor (machine " + std::to_string(le16(file, 0x12)) + ")");
    const u32 entry = le32(file, 0x18), phoff = le32(file, 0x1C);
    const u16 phentsize = le16(file, 0x2A), phnum = le16(file, 0x2C);
    if (phnum == 0 || phentsize < 32) throw FormatError("the program's ELF has no program headers");

    struct Segment {
        u32 vaddr, offset, size;
    };
    std::vector<Segment> segments;
    for (u32 i = 0; i < phnum; ++i) {
        const size_t at = size_t(phoff) + size_t(i) * phentsize;
        if (at + 32 > file.size()) throw FormatError("the program's ELF header table is cut short");
        if (le32(file, at) != kPtLoad) continue;
        const u32 offset = le32(file, at + 4), vaddr = le32(file, at + 8), filesz = le32(file, at + 16);
        if (filesz == 0) continue; // (only memory to clear: nothing to read)
        if (size_t(offset) + size_t(filesz) > file.size()) throw FormatError("a segment of the program's ELF is cut short");
        if (u64(vaddr) + u64(filesz) > 0xFFFFFFFFull) throw FormatError("a segment of the program's ELF lies outside the address space");
        segments.push_back({vaddr, offset, filesz});
    }
    if (segments.empty()) throw FormatError("the program's ELF has no loadable segment");

    u32 low = segments[0].vaddr;
    u64 high = 0;
    for (const Segment& s : segments) {
        if (s.vaddr < low) low = s.vaddr;
        if (u64(s.vaddr) + s.size > high) high = u64(s.vaddr) + s.size;
    }
    if (high - low > kMaxImage) throw FormatError("the program's ELF spreads over " + std::to_string(high - low) + " bytes");

    FlatProgram p;
    p.load_address = low;
    p.entry_point = entry;
    p.segments = u32(segments.size());
    p.image = Bytes(size_t(high - low), 0);
    for (const Segment& s : segments) std::memcpy(p.image.data() + (s.vaddr - low), file.data() + s.offset, s.size);
    return p;
}

namespace {

inline u32 rotl(u32 v, int c) { return (v << c) | (v >> (32 - c)); }

// Salsa20/20's core (D. J. Bernstein's specification): 64 bytes of key stream from the 16 words of state.
void salsa20_core(u8 out[64], const u32 in[16]) {
    u32 x[16];
    for (int i = 0; i < 16; ++i) x[i] = in[i];
    for (int i = 0; i < 10; ++i) {
        x[4] ^= rotl(x[0] + x[12], 7), x[8] ^= rotl(x[4] + x[0], 9), x[12] ^= rotl(x[8] + x[4], 13), x[0] ^= rotl(x[12] + x[8], 18);
        x[9] ^= rotl(x[5] + x[1], 7), x[13] ^= rotl(x[9] + x[5], 9), x[1] ^= rotl(x[13] + x[9], 13), x[5] ^= rotl(x[1] + x[13], 18);
        x[14] ^= rotl(x[10] + x[6], 7), x[2] ^= rotl(x[14] + x[10], 9), x[6] ^= rotl(x[2] + x[14], 13), x[10] ^= rotl(x[6] + x[2], 18);
        x[3] ^= rotl(x[15] + x[11], 7), x[7] ^= rotl(x[3] + x[15], 9), x[11] ^= rotl(x[7] + x[3], 13), x[15] ^= rotl(x[11] + x[7], 18);
        x[1] ^= rotl(x[0] + x[3], 7), x[2] ^= rotl(x[1] + x[0], 9), x[3] ^= rotl(x[2] + x[1], 13), x[0] ^= rotl(x[3] + x[2], 18);
        x[6] ^= rotl(x[5] + x[4], 7), x[7] ^= rotl(x[6] + x[5], 9), x[4] ^= rotl(x[7] + x[6], 13), x[5] ^= rotl(x[4] + x[7], 18);
        x[11] ^= rotl(x[10] + x[9], 7), x[8] ^= rotl(x[11] + x[10], 9), x[9] ^= rotl(x[8] + x[11], 13), x[10] ^= rotl(x[9] + x[8], 18);
        x[12] ^= rotl(x[15] + x[14], 7), x[13] ^= rotl(x[12] + x[15], 9), x[14] ^= rotl(x[13] + x[12], 13), x[15] ^= rotl(x[14] + x[13], 18);
    }
    for (int i = 0; i < 16; ++i) {
        const u32 v = x[i] + in[i];
        out[4 * i] = u8(v), out[4 * i + 1] = u8(v >> 8), out[4 * i + 2] = u8(v >> 16), out[4 * i + 3] = u8(v >> 24);
    }
}

} // namespace

Bytes decrypt_gt4o_core(const Bytes& file) {
    constexpr size_t kIv = 8, kCheck = 4;
    if (file.size() < kIv + kCheck + 16) throw FormatError("the program is too short to be Gran Turismo 4 Online's");
    // The key "PolyphonyDigital", stored with every byte xor 0x55.
    static const u8 kStored[16] = {0x05, 0x3A, 0x39, 0x2C, 0x25, 0x3D, 0x3A, 0x3B, 0x2C, 0x11, 0x3C, 0x32, 0x3C, 0x21, 0x34, 0x39};
    u32 key[4];
    for (int i = 0; i < 4; ++i) {
        u8 b[4];
        for (int j = 0; j < 4; ++j) b[j] = u8(kStored[4 * i + j] ^ 0x55);
        key[i] = u32(b[0]) | (u32(b[1]) << 8) | (u32(b[2]) << 16) | (u32(b[3]) << 24);
    }
    u32 state[16];
    state[0] = 0x61707865, state[5] = 0x3120646E, state[10] = 0x79622D36, state[15] = 0x6B206574; // "expand 16-byte k"
    for (int i = 0; i < 4; ++i) state[1 + i] = key[i], state[11 + i] = key[i];
    state[6] = le32(file, 0), state[7] = le32(file, 4); // the IV
    state[8] = state[9] = 0;                              // the block counter

    const size_t n = file.size() - kIv - kCheck;
    Bytes out(n, 0);
    u8 block[64];
    for (size_t at = 0; at < n; at += 64) {
        salsa20_core(block, state);
        if (++state[8] == 0) ++state[9];
        const size_t take = n - at < 64 ? n - at : 64;
        for (size_t i = 0; i < take; ++i) out[at + i] = u8(file[kIv + at + i] ^ block[i]);
    }
    return out;
}

} // namespace gt4r
