#pragma once

#include <cstdint>

namespace wwf::audio {

struct SoundEvent {
    enum Kind { port_byte, command_word, reset_asserted, reset_released, boot_pulse };

    Kind kind;
    int value;

    // The reference trace and older saves store raw port bytes, including reset markers.
    template<class Write>
    void write_port_bytes(Write write) const
    {
        if (kind == command_word) {
            write(value >> 8);
            write(value & 0xff);
        } else if (kind == reset_asserted || kind == reset_released) {
            write(kind == reset_asserted ? -1 : -2);
        } else {
            write(value);
        }
    }
};

} // namespace wwf::audio
