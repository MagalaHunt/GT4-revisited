#pragma once

// The game's program as a disc stores it when it is not the retail disc's packed CORE.GT4 beside a small boot program:
//  - a unified executable: one ELF that is the boot program and the game both (the discs made from Gran Turismo 4 Online's
//    Public Beta, SCUS-97436, by the modders whose builds have no CORE.GT4: the boot file SCUS_974.36 is the whole program);
//  - Gran Turismo 4 Online's own CORE.GT4, whose packed program has an encryption layer over it (Salsa20, a 16-byte key).

#include "gt4r/base/types.h"

namespace gt4r {

// The program's loadable segments laid out at their addresses, as the shared engine's CoreImage holds a program.
struct FlatProgram {
    u32 load_address = 0; // the lowest segment's address
    u32 entry_point = 0;
    u32 segments = 0;
    Bytes image; // from load_address to the end of the last segment's file bytes (zeros between the segments)
};

// Whether the file starts as an ELF file does.
bool is_elf(const Bytes& file);

// A 32-bit little-endian MIPS ELF's loadable segments laid out at their addresses. Throws FormatError, its message for the
// player (and the log): what the file is when it is not what a program is.
FlatProgram flatten_elf(const Bytes& file);

// Gran Turismo 4 Online's CORE.GT4 without its encryption layer: the 8 bytes of IV, the Salsa20-encrypted packed program and
// the 4 bytes of checksum that end the file (docs of the Gran Turismo Modding Hub, "CORE - PS2 Executables"). The result is
// what retail's CORE.GT4 is: the packed program the shared engine decodes. Throws FormatError for a file too short to be one.
Bytes decrypt_gt4o_core(const Bytes& file);

} // namespace gt4r
