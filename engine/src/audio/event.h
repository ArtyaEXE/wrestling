#pragma once

#include <cstdint>

namespace wwf::audio {

struct SoundEvent {
    enum Kind { port_byte, command_word };

    Kind kind;
    int value;

    // The reference trace and older saves store raw port bytes, including reset markers.
    template<class Write>
    void write_port_bytes(Write write) const
    {
        if (kind == command_word) {
            write(value >> 8);
            write(value & 0xff);
        } else {
            write(value);
        }
    }
};

} // namespace wwf::audio
