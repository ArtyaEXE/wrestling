#include "coop_log.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace wwf {
namespace {
double ms(CoopLog::Clock::duration time) { return std::chrono::duration<double, std::milli>(time).count(); }
constexpr const char *stage_names[] = {"loop", "hash", "logic", "mix", "present", "rx_gap", "rx_dispatch", "input_wait"};
}
CoopLog::CoopLog(const std::string &executable, uint64_t match, uint64_t build, bool host, bool relay,
                 unsigned delay, double lobby_rtt)
{
    const auto utc = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &utc);
#else
    gmtime_r(&utc, &tm);
#endif
    char stamp[32]{}, name[128]{};
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%SZ", &tm);
    std::snprintf(name, sizeof(name), "%s-%016llx-%s.log", stamp, static_cast<unsigned long long>(match),
                  host ? "host" : "guest");
    auto open = [&](std::filesystem::path dir) {
        std::error_code error;
        std::filesystem::create_directories(dir, error);
        if (!error) file_.open(dir / name, std::ios::app);
    };
    open(std::filesystem::path(executable).parent_path() / "logs");
    if (!file_.is_open()) {
        if (const auto *local = std::getenv("LOCALAPPDATA")) {
            file_.clear();
            open(std::filesystem::path(local) / "WWF" / "Arcade" / "logs");
        }
    }
    if (!file_.is_open()) {
        std::fprintf(stderr, "Co-op: could not open match log\n");
        return;
    }
    writer_ = std::thread(&CoopLog::write_loop, this);
    event(0, "start", "utc=%s match=%016llx build=%016llx role=%s transport=%s delay_frames=%u lobby_peak_rtt_ms=%.1f",
          stamp, static_cast<unsigned long long>(match), static_cast<unsigned long long>(build),
          host ? "host" : "guest", relay ? "relay" : "lan", delay, lobby_rtt);
}
CoopLog::~CoopLog()
{
    if (!writer_.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    changed_.notify_one();
    writer_.join();
}
void CoopLog::event(uint32_t frame, const char *name, const char *format, ...)
{
    if (ended_ || !writer_.joinable()) return;
    char details[640], line[800];
    va_list args;
    va_start(args, format);
    std::vsnprintf(details, sizeof(details), format, args);
    va_end(args);
    std::snprintf(line, sizeof(line), "t_ms=%.1f frame=%u event=%s %s", ms(Clock::now()-start_), frame, name, details);
    std::lock_guard<std::mutex> lock(mutex_);
    if (lines_.size() >= 256) { ++lost_; return; }
    lines_.emplace_back(line);
    changed_.notify_one();
}
void CoopLog::write_loop()
{
    std::deque<std::string> batch;
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        changed_.wait(lock, [&] { return stop_ || !lines_.empty(); });
        if (stop_ && lines_.empty()) break;
        lines_.swap(batch);
        const auto lost = lost_;
        lost_ = 0;
        lock.unlock();
        for (const auto &line : batch) file_ << line << '\n';
        if (lost) file_ << "event=log_overflow dropped=" << lost << '\n';
        file_.flush();
        batch.clear();
        lock.lock();
    }
}
void CoopLog::duration(uint32_t frame, Stage stage, double value)
{
    peaks_[stage] = std::max(peaks_[stage], value);
    if (value >= 40) event(frame, "slow", "stage=%s ms=%.1f", stage_names[stage], value);
}
void CoopLog::received(uint32_t frame, uint32_t target, Clock::time_point arrived)
{
    if (last_rx_ != Clock::time_point{}) duration(frame, rx_gap, ms(arrived-last_rx_));
    last_rx_ = arrived;
    last_target_ = target;
    duration(frame, rx_dispatch, ms(Clock::now()-arrived));
}
void CoopLog::input(uint32_t frame, bool ready, size_t buffered, size_t unsent)
{
    const auto now = Clock::now();
    buffered_ = buffered;
    unsent_ = unsent;
    if (!ready) {
        if (wait_start_ == Clock::time_point{}) wait_start_ = now;
        if (!long_wait_ && ms(now-wait_start_) >= 40) {
            event(frame, "waiting", "remote_frames=%zu unsent_bytes=%zu last_rx_frame=%u", buffered, unsent, last_target_);
            long_wait_ = true;
        }
    } else if (wait_start_ != Clock::time_point{}) {
        duration(frame, input_wait, ms(now-wait_start_));
        wait_start_ = {};
        long_wait_ = false;
    }
    if (now-interval_ >= std::chrono::seconds(1)) summary(frame, now);
}
void CoopLog::audio(uint32_t frame, double queued_ms, bool underrun)
{
    if (min_audio_ms_ < 0 || queued_ms < min_audio_ms_) min_audio_ms_ = queued_ms;
    if (underrun) { ++underruns_; event(frame, "audio_underrun"); }
}
void CoopLog::summary(uint32_t frame, Clock::time_point now)
{
    const double elapsed = ms(now-interval_);
    event(frame, "sample", "window_ms=%.1f sim_fps=%.1f remote_frames=%zu unsent_bytes=%zu last_rx_frame=%u "
          "rx_age_ms=%.1f waiting_ms=%.1f audio_min_ms=%.1f underruns=%u max_loop_ms=%.1f max_hash_ms=%.1f "
          "max_logic_ms=%.1f max_mix_ms=%.1f max_present_ms=%.1f max_rx_gap_ms=%.1f max_dispatch_ms=%.1f max_wait_ms=%.1f",
          elapsed, elapsed > 0 ? (frame-last_frame_)*1000.0/elapsed : 0, buffered_, unsent_, last_target_,
          last_rx_ == Clock::time_point{} ? -1.0 : ms(now-last_rx_),
          wait_start_ == Clock::time_point{} ? 0.0 : ms(now-wait_start_), min_audio_ms_, underruns_,
          peaks_[loop], peaks_[hash], peaks_[logic], peaks_[mix], peaks_[present], peaks_[rx_gap], peaks_[rx_dispatch], peaks_[input_wait]);
    interval_ = now;
    last_frame_ = frame;
    peaks_.fill(0);
    min_audio_ms_ = -1;
    underruns_ = 0;
}
void CoopLog::finish(uint32_t frame, const char *reason)
{
    if (ended_) return;
    summary(frame, Clock::now());
    event(frame, "end", "reason=%s", reason);
    ended_ = true;
}
}
