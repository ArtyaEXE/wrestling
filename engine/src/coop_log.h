#pragma once
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

namespace wwf {
class CoopLog {
public:
    using Clock = std::chrono::steady_clock;
    enum Stage { loop, hash, logic, mix, present, rx_gap, rx_dispatch, input_wait, stage_count };
    CoopLog(const std::string &executable, uint64_t match, uint64_t build, bool host, bool relay,
            unsigned delay, double lobby_rtt);
    ~CoopLog();
    void event(uint32_t frame, const char *name, const char *format = "", ...);
    void duration(uint32_t frame, Stage stage, double ms);
    void received(uint32_t frame, uint32_t target, Clock::time_point arrived);
    void input(uint32_t frame, bool ready, size_t buffered, size_t unsent);
    void audio(uint32_t frame, double queued_ms, bool underrun);
    void finish(uint32_t frame, const char *reason);
private:
    void write_loop();
    void summary(uint32_t frame, Clock::time_point now);
    std::ofstream file_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::string> lines_;
    std::thread writer_;
    bool stop_ = false, ended_ = false;
    unsigned lost_ = 0;
    Clock::time_point start_ = Clock::now(), interval_ = start_, last_rx_{}, wait_start_{};
    bool long_wait_ = false;
    uint32_t last_frame_ = 0, last_target_ = 0;
    unsigned underruns_ = 0;
    size_t buffered_ = 0, unsent_ = 0;
    double min_audio_ms_ = -1;
    std::array<double, stage_count> peaks_{};
};
}
