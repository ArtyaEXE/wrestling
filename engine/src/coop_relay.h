#pragma once
#include <cstdint>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace wwf {
// All Windows network I/O runs off the game and menu threads.
class CoopRelay {
public:
    struct Event {
        enum Kind { waiting, ready, packet, occupied, missing, error } kind;
        std::vector<uint8_t> bytes;
        std::string message;
        std::chrono::steady_clock::time_point arrived{};
    };
    CoopRelay(const std::string &endpoint, bool host, uint32_t room, uint64_t signature, bool prefer_doh = false);
    ~CoopRelay();
    bool next(Event &event);
    void send(std::vector<uint8_t> &bytes);
    void drain();
    bool used_doh();
    std::string last_stage();
    CoopRelay(const CoopRelay &) = delete;
    CoopRelay &operator=(const CoopRelay &) = delete;
private:
    struct Shared;
    std::shared_ptr<Shared> io_;
};
}
