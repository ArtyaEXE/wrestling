#pragma once
#include "input.h"
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace wwf {
class CoopRelay;
class CoopLog;
class CoopLink {
public:
    enum class State { idle, waiting, connecting, handshake, ready, syncing, playing, ended };
    CoopLink(uint64_t signature, std::string endpoint, std::string executable);
    ~CoopLink();
    CoopLink(const CoopLink &) = delete;
    CoopLink &operator=(const CoopLink &) = delete;
    void host();
    void play_with_partner();
    bool relay_available() const { return !endpoint_.empty(); }
    bool partner_available() const { return partner_room_ && relay_available(); }
    std::string partner_code() const;
    bool create_partner();
    enum class PairSettings { saved, invalid_code, write_failed };
    PairSettings save_partner(const std::string &code);
    bool pairing() const { return pairing_; }
    void join(const std::string &invite);
    void poll();
    void start();
    bool input(uint16_t buttons, uint64_t state_hash, ArcadeInput &both);
    void finish();
    CoopLog *log() const { return log_.get(); }
    State state() const { return state_; }
    bool hosting() const { return host_; }
    bool needs_hash() const { return !sent_ && frame_ % 120 == 0; }
    const std::string &invite() const { return invite_; }
    const std::string &message() const { return message_; }
    std::string last_stage();
private:
    void packet(uint8_t type, uint32_t number, uint64_t value);
    void receive(uint8_t type, uint32_t number, uint64_t value);
    void end(const char *message);
    void drop_candidate();
    void connected();
    void decode_packets();
    void poll_relay();
    void connect_partner(bool host);
    void begin_play();
    bool available_ = false, host_ = false, sent_ = false;
    State state_ = State::idle;
    uintptr_t listener_ = ~uintptr_t(0), peer_ = ~uintptr_t(0);
    std::vector<uint8_t> outgoing_, incoming_;
    std::deque<uint64_t> remote_;
    std::deque<uint64_t> local_delay_;
    std::chrono::steady_clock::time_point activity_;
    uint64_t signature_, local_ = 0;
    uint32_t code_ = 0, frame_ = 0;
    std::wstring partner_pinned_;  // the host attempt's address, for the join switch
    uint32_t partner_room_ = 0;
    uint64_t partner_key_ = 0;
    bool pairing_ = false, retried_partner_ = false;
    uint32_t delay_frames_ = 0, probe_ = 0;
    std::chrono::steady_clock::time_point probe_sent_;
    bool match_probe_pending_ = false;
    double max_rtt_seconds_ = 0;
    std::string invite_, message_;
    std::string endpoint_;
    std::string executable_;
    uint64_t match_id_ = 0;
    std::chrono::steady_clock::time_point arrived_;
    std::unique_ptr<CoopLog> log_;
    std::string disconnect_;
    std::unique_ptr<CoopRelay> relay_;
};
}
