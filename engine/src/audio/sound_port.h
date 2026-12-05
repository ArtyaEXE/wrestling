#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace wwf::audio {

// The command and reply state needed by old sound-port reads and FWM3 saves.
struct SoundPort {
    int have_high = 0, boot_pending = 0, reset_held = 0;
    uint16_t high = 0, replies[8] = {};
    int reply_count = 0;

    void reset(bool held)
    {
        if (reset_held && !held) {
            reply_count = 0;
            replies[reply_count++] = 0x79;
            replies[reply_count++] = 0x01;
            have_high = 0;
            boot_pending = 1;
        }
        reset_held = held;
    }

    uint16_t read_reply()
    {
        boot_pending = 0;
        if (!reply_count) return 0xffff;
        const auto reply = replies[0];
        std::memmove(replies, replies + 1, static_cast<size_t>(--reply_count) * sizeof replies[0]);
        return reply;
    }

    void write_byte(uint8_t byte)
    {
        if (boot_pending) {
            boot_pending = 0;
            reply_count = 0;
        } else if (!have_high) {
            high = byte;
            have_high = 1;
        } else {
            have_high = 0;
            reply_to(static_cast<uint16_t>(high << 8 | byte));
        }
    }

    void write_boot_pulse(uint8_t byte)
    {
        // The original byte-wide store reads the full sound port before writing its low byte.
        read_reply();
        write_byte(byte);
    }

    void write_command(uint16_t command)
    {
        if (have_high || boot_pending) {
            write_byte(static_cast<uint8_t>(command >> 8));
            write_byte(static_cast<uint8_t>(command));
        } else {
            high = command >> 8;
            reply_to(command);
        }
    }

private:
    void reply_to(uint16_t command)
    {
        if (command == 999 && reply_count < 8) replies[reply_count++] = 0x0013;
    }
};

} // namespace wwf::audio
