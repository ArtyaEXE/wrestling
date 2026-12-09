#include "coop.h"
#include "coop_relay.h"
#include "coop_log.h"
#include "core.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#endif
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <cstdio>
#include <random>

namespace wwf {
namespace {
constexpr uintptr_t invalid = ~uintptr_t(0);
constexpr uint16_t port = 43819;
constexpr uint32_t max_delay_frames = 12;
constexpr char pair_file[] = "coop-partner.txt";
enum Message : uint8_t { hello = 1, admitted, begin_match, controls, ping, pong };
using Clock = std::chrono::steady_clock;
bool parse_partner_code(const std::string &code, uint32_t &room, uint64_t &key)
{
    if (code.size() != 25 || code.front() == '0') return false;
    const char *split = code.data() + 9;
    const char *end = code.data() + code.size();
    const auto number = std::from_chars(code.data(), split, room);
    const auto token = std::from_chars(split, end, key, 16);
    return number.ec == std::errc{} && number.ptr == split
        && token.ec == std::errc{} && token.ptr == end && key != 0;
}
std::string format_partner_code(uint32_t room, uint64_t key)
{
    char code[26];
    std::snprintf(code, sizeof(code), "%09u%016llX", room, static_cast<unsigned long long>(key));
    return code;
}
#ifdef _WIN32
using Socket = SOCKET;
bool pending() { const int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
bool nonblock(Socket s) { u_long yes = 1; return ioctlsocket(s, FIONBIO, &yes) == 0; }
void close_socket(Socket s) { closesocket(s); }
#else
using Socket = int;
bool pending() { return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS || errno == EINTR; }
bool nonblock(Socket s) { return fcntl(s, F_SETFL, O_NONBLOCK) == 0; }
void close_socket(Socket s) { close(s); }
#endif
void release(uintptr_t &s) { if (s != invalid) close_socket(static_cast<Socket>(s)); s = invalid; }
std::string local_ip()
{
#ifdef _WIN32
    // A tunnel or host-only adapter can be listed before the LAN address in DNS.
    ULONG size = 15000;
    std::vector<unsigned char> buffer(size);
    ULONG result;
    IP_ADAPTER_ADDRESSES *adapters;
    do {
        buffer.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
        result = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, adapters, &size);
    } while (result == ERROR_BUFFER_OVERFLOW);
    if (result == NO_ERROR) {
        std::string best;
        ULONG metric = 0;
        for (auto a = adapters; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp || !a->FirstGatewayAddress ||
                (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211)) continue;
            if (!best.empty() && a->Ipv4Metric >= metric) continue;
            for (auto ip = a->FirstUnicastAddress; ip; ip = ip->Next) {
                if (ip->DadState != IpDadStatePreferred || ip->Address.lpSockaddr->sa_family != AF_INET) continue;
                const auto address = reinterpret_cast<const sockaddr_in *>(ip->Address.lpSockaddr);
                char text[INET_ADDRSTRLEN]{};
                if (inet_ntop(AF_INET, &address->sin_addr, text, sizeof(text))) {
                    best = text;
                    metric = a->Ipv4Metric;
                    break;
                }
            }
        }
        if (!best.empty()) return best;
    }
#endif
    char name[256]{};
    addrinfo hints{}, *list = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    std::string answer = "127.0.0.1";
    if (!gethostname(name, sizeof(name)) && !getaddrinfo(name, nullptr, &hints, &list)) {
        for (auto p = list; p; p = p->ai_next) {
            const auto address = reinterpret_cast<sockaddr_in *>(p->ai_addr)->sin_addr;
            if ((ntohl(address.s_addr) >> 24) == 127) continue;
            char ip[INET_ADDRSTRLEN]{};
            if (inet_ntop(AF_INET, &address, ip, sizeof(ip))) { answer = ip; break; }
        }
        freeaddrinfo(list);
    }
    return answer;
}
}
CoopLink::CoopLink(uint64_t signature, std::string endpoint, std::string executable)
    : signature_(signature), endpoint_(std::move(endpoint)), executable_(std::move(executable))
{
    // The launcher uses the player profile as the working directory.
    // Portable builds can also carry an existing pair next to the executable.
    std::ifstream file(pair_file);
    if (!file) file.open(std::filesystem::path(executable_).parent_path() / pair_file);
    std::string room, key, extra;
    uint32_t id = 0;
    uint64_t value = 0;
    if (file >> room >> key && !(file >> extra) && room.size() == 9 && key.size() == 16
        && parse_partner_code(room + key, id, value)) {
        partner_room_ = id;
        partner_key_ = value;
    }
#ifdef _WIN32
    WSADATA data{};
    available_ = WSAStartup(MAKEWORD(2,2), &data) == 0;
#else
    available_ = true;
#endif
}
std::string CoopLink::partner_code() const
{
    return partner_room_ ? format_partner_code(partner_room_, partner_key_) : std::string{};
}
bool CoopLink::create_partner()
{
    std::random_device random;
    const auto room = std::uniform_int_distribution<uint32_t>(100000000, 999999999)(random);
    const auto key = std::uniform_int_distribution<uint64_t>(1, UINT64_MAX)(random);
    return save_partner(format_partner_code(room, key)) == PairSettings::saved;
}
CoopLink::PairSettings CoopLink::save_partner(const std::string &code)
{
    uint32_t room = 0;
    uint64_t key = 0;
    if (!parse_partner_code(code, room, key)) return PairSettings::invalid_code;
    const std::filesystem::path temp = "coop-partner.txt.tmp";
    std::ofstream file(temp, std::ios::trunc);
    file << code.substr(0, 9) << ' ' << code.substr(9) << '\n';
    file.close();
    std::error_code error;
    if (file) std::filesystem::rename(temp, pair_file, error);
    if (!file || error) {
        std::filesystem::remove(temp, error);
        return PairSettings::write_failed;
    }
    partner_room_ = room;
    partner_key_ = key;
    return PairSettings::saved;
}
CoopLink::~CoopLink()
{
    if (log_) log_->finish(frame_, "session closed");
    release(peer_); release(listener_);
#ifdef _WIN32
    if (available_) WSACleanup();
#endif
}
void CoopLink::end(const char *message)
{
    if (log_) log_->finish(frame_, message);
    relay_.reset();
    release(peer_); release(listener_); state_ = State::ended; message_ = message;
}
void CoopLink::connect_partner(bool host)
{
    host_ = host;
    state_ = State::connecting;
    // The existing relay compares this value before admitting a guest. A different
    // pair with a colliding room number must also match the pair key and game build.
    const auto pinned = host ? std::wstring{} : partner_pinned_;
    partner_pinned_.clear();
    relay_ = std::make_unique<CoopRelay>(endpoint_, host, partner_room_, signature_ ^ partner_key_, pinned);
}
void CoopLink::play_with_partner()
{
    if (!partner_available()) return end("PARTNER NOT CONFIGURED");
    pairing_ = true;
    connect_partner(true);
}
void CoopLink::host()
{
    if (!endpoint_.empty()) {
        std::random_device random;
        code_ = std::uniform_int_distribution<uint32_t>(100000000, 999999999)(random);
        host_ = true;
        state_ = State::connecting;
        relay_ = std::make_unique<CoopRelay>(endpoint_, true, code_, signature_);
        return;
    }
    if (!available_) return end("NETWORK UNAVAILABLE");
    listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_port = htons(port);
    if (listener_ == invalid || !nonblock(listener_) ||
        bind(listener_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) || listen(listener_, 2))
        return end("CANNOT OPEN LOBBY PORT");
    host_ = true;
    std::random_device random;
    code_ = std::uniform_int_distribution<uint32_t>(100000, 999999)(random);
    invite_ = local_ip() + ":" + std::to_string(code_);
    state_ = State::waiting;
}
void CoopLink::join(const std::string &invite)
{
    if (invite.size() == 9 && invite[0] != '0' && invite.find_first_not_of("0123456789") == std::string::npos) {
        if (endpoint_.empty()) return end("RELAY NOT CONFIGURED");
        code_ = static_cast<uint32_t>(std::stoul(invite));
        state_ = State::connecting;
        relay_ = std::make_unique<CoopRelay>(endpoint_, false, code_, signature_);
        return;
    }
    const auto pos = invite.find(':');
    sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_port = htons(port);
    if (pos == std::string::npos || invite.size() - pos != 7 || invite[pos+1] == '0' ||
        invite.find_first_not_of("0123456789", pos+1) != std::string::npos ||
        inet_pton(AF_INET, invite.substr(0,pos).c_str(), &addr.sin_addr) != 1) return end("INVALID INVITE");
    code_ = static_cast<uint32_t>(std::stoul(invite.substr(pos+1)));
    if (!available_) return end("NETWORK UNAVAILABLE");
    peer_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (peer_ == invalid || !nonblock(peer_)) return end("NETWORK UNAVAILABLE");
    state_ = State::connecting; activity_ = Clock::now();
    if (!connect(peer_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr))) connected();
    else if (!pending()) end("CANNOT REACH HOST");
}
void CoopLink::packet(uint8_t type, uint32_t number, uint64_t value)
{
    outgoing_.push_back(type);
    for (int s = 24; s >= 0; s -= 8) outgoing_.push_back(static_cast<uint8_t>(number >> s));
    for (int s = 56; s >= 0; s -= 8) outgoing_.push_back(static_cast<uint8_t>(value >> s));
}
void CoopLink::connected()
{
    int yes = 1;
    setsockopt(peer_, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&yes), sizeof(yes));
    state_ = State::handshake; activity_ = Clock::now();
    if (!host_) packet(hello, code_, signature_);
}
void CoopLink::drop_candidate()
{
    release(peer_); incoming_.clear(); outgoing_.clear(); state_ = State::waiting;
}
void CoopLink::receive(uint8_t type, uint32_t number, uint64_t value)
{
    if (state_ == State::playing && type == ping) {
        packet(pong, number, 0);
        return;
    }
    if (state_ == State::playing && type == pong && match_probe_pending_ && number == probe_) {
        // Includes scheduling on both clients. The relay timestamps receipt on its I/O thread.
        log_->event(frame_, "rtt", "ms=%.1f", std::chrono::duration<double, std::milli>(arrived_ - probe_sent_).count());
        match_probe_pending_ = false;
        return;
    }
    if (state_ == State::handshake && host_) {
        if (type != hello || number != code_ || value != signature_) return drop_candidate();
        release(listener_); packet(admitted, 0, signature_); state_ = State::ready; return;
    }
    if (state_ == State::handshake && !host_ && type == admitted && value == signature_) {
        state_ = State::ready; return;
    }
    if (relay_ && !host_ && (state_ == State::ready || state_ == State::syncing) && type == ping) {
        state_ = State::syncing;
        packet(pong, number, 0);
        return;
    }
    if (relay_ && host_ && state_ == State::syncing && type == pong && number == probe_) {
        const auto now = Clock::now();
        max_rtt_seconds_ = std::max(max_rtt_seconds_, std::chrono::duration<double>(now - probe_sent_).count());
        if (probe_ < 3) {
            probe_sent_ = now;
            packet(ping, ++probe_, 0);
        } else {
            delay_frames_ = static_cast<uint32_t>(std::clamp(std::ceil(max_rtt_seconds_ * kArcadeHz / 2) + 1,
                                                            3.0, static_cast<double>(max_delay_frames)));
            std::printf("Co-op relay: peak lobby RTT %.0f ms, input delay %u frames\n", max_rtt_seconds_ * 1000, delay_frames_);
            packet(begin_match, delay_frames_, match_id_);
            begin_play();
        }
        return;
    }
    if (!host_ && type == begin_match &&
        ((relay_ && state_ == State::syncing && number >= 3 && number <= max_delay_frames) ||
         (!relay_ && state_ == State::ready && number == 0))) {
        delay_frames_ = number;
        match_id_ = value;
        begin_play(); return;
    }
    if (state_ == State::playing && type == controls && remote_.size() < 2 * delay_frames_ + 2 &&
        number == frame_ + remote_.size() && (value & 0xffffu) <= 1023) {
        if (log_) log_->received(frame_, number, arrived_);
        remote_.push_back(value); return;
    }
    end("SESSION DATA MISMATCH");
}
void CoopLink::poll()
{
    if (relay_) return poll_relay();
    if (state_ == State::waiting) {
        peer_ = accept(listener_, nullptr, nullptr);
        if (peer_ == invalid) { if (!pending()) end("LOBBY CLOSED"); return; }
        if (!nonblock(peer_)) return drop_candidate();
        connected();
    }
    if (peer_ == invalid) return;
    if ((state_ == State::connecting || state_ == State::handshake || state_ == State::playing) &&
        Clock::now() - activity_ > std::chrono::seconds(10)) {
        if (state_ == State::handshake && host_) return drop_candidate();
        return end("CONNECTION TIMED OUT");
    }
    if (state_ == State::connecting) {
        fd_set wr, ex; FD_ZERO(&wr); FD_ZERO(&ex); FD_SET(peer_, &wr); FD_SET(peer_, &ex);
        timeval now{};
        const int count = select(static_cast<int>(peer_)+1, nullptr, &wr, &ex, &now);
        if (!count) return;
        int err = 0;
#ifdef _WIN32
        int length = sizeof(err);
#else
        socklen_t length = sizeof(err);
#endif
        if (count < 0 || getsockopt(peer_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&err), &length) || err)
            return end("CANNOT REACH HOST");
        connected();
    }
    if (!outgoing_.empty()) {
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        const int n = send(peer_, reinterpret_cast<const char *>(outgoing_.data()), static_cast<int>(outgoing_.size()), flags);
        if (n > 0) outgoing_.erase(outgoing_.begin(), outgoing_.begin()+n);
        else if (!pending()) return end("PLAYER DISCONNECTED");
    }
    uint8_t buf[104];
    const int n = recv(peer_, reinterpret_cast<char *>(buf), sizeof(buf), 0);
    if (n < 0 && pending()) return;
    if (n <= 0) {
        if (state_ == State::handshake && host_) return drop_candidate();
        return end(state_ == State::handshake ? "CHECK INVITE AND BUILD" : "PLAYER DISCONNECTED");
    }
    if (state_ != State::handshake) activity_ = Clock::now();
    incoming_.insert(incoming_.end(), buf, buf+n);
    arrived_ = Clock::now();
    decode_packets();
}
void CoopLink::decode_packets()
{
    while (incoming_.size() >= 13 && (peer_ != invalid || relay_)) {
        uint32_t number = 0; uint64_t value = 0;
        for (int i=1; i<5; ++i) number = (number << 8) | incoming_[i];
        for (int i=5; i<13; ++i) value = (value << 8) | incoming_[i];
        const auto type = incoming_.front();
        incoming_.erase(incoming_.begin(), incoming_.begin()+13);
        receive(type, number, value);
    }
}
void CoopLink::poll_relay()
{
    if (!outgoing_.empty()) relay_->send(outgoing_);
    CoopRelay::Event event;
    while (relay_ && relay_->next(event)) {
        activity_ = Clock::now();
        switch (event.kind) {
        case CoopRelay::Event::waiting:
            if (!host_ || state_ != State::connecting) return end("INVALID ROOM STATE");
            if (!pairing_) invite_ = std::to_string(code_);
            state_ = State::waiting;
            break;
        case CoopRelay::Event::ready:
            if (state_ != (host_ ? State::waiting : State::connecting)) return end("INVALID ROOM STATE");
            state_ = State::ready;
            if (pairing_ && host_) start();
            break;
        case CoopRelay::Event::packet:
            arrived_ = event.arrived;
            incoming_.insert(incoming_.end(), event.bytes.begin(), event.bytes.end());
            decode_packets();
            break;
        case CoopRelay::Event::occupied:
            if (pairing_ && host_ && state_ == State::connecting) {
                partner_pinned_ = relay_->last_address();
                return connect_partner(false);
            }
            return end(event.message.c_str());
        case CoopRelay::Event::missing:
            // The other player closed the room between our host and join requests.
            if (pairing_ && !host_ && !retried_partner_) {
                retried_partner_ = true;
                return connect_partner(true);
            }
            return end(event.message.c_str());
        case CoopRelay::Event::error:
            if (state_ == State::playing && event.message == "PLAYER DISCONNECTED") {
                disconnect_ = event.message;
                break;
            }
            return end(event.message.c_str());
        }
    }
    if (!disconnect_.empty() && remote_.empty()) return end(disconnect_.c_str());
    if ((state_ == State::playing || state_ == State::syncing) && Clock::now() - activity_ > std::chrono::seconds(10))
        end("CONNECTION TIMED OUT");
}
std::string CoopLink::last_stage()
{
    return relay_ ? relay_->last_stage() : std::string();
}
void CoopLink::start()
{
    if (!host_ || state_ != State::ready) return;
    std::random_device random;
    match_id_ = static_cast<uint64_t>(random()) << 32;
    match_id_ |= random();
    if (relay_) {
        state_ = State::syncing;
        activity_ = probe_sent_ = Clock::now();
        packet(ping, ++probe_, 0);
        return;
    }
    packet(begin_match, 0, match_id_); begin_play();
}
void CoopLink::begin_play()
{
    state_ = State::playing;
    probe_sent_ = Clock::now();
    log_ = std::make_unique<CoopLog>(executable_, match_id_, signature_, host_, relay_ != nullptr,
                                     delay_frames_, relay_ && host_ ? max_rtt_seconds_ * 1000 : -1);
    activity_ = Clock::now();
    if (relay_) {
        local_delay_.assign(delay_frames_, 0);
        remote_.assign(delay_frames_, 0);
    }
}
bool CoopLink::input(uint16_t buttons, uint64_t hash, ArcadeInput &both)
{
    if (state_ != State::playing) return false;
    const auto now = Clock::now();
    if (!match_probe_pending_ && outgoing_.empty() && now - probe_sent_ >= std::chrono::seconds(2)) {
        packet(ping, ++probe_, 0);
        match_probe_pending_ = true;
        probe_sent_ = now;
    }
    if (!sent_) {
        local_ = (hash << 16) | (buttons & 1023u);
        if (relay_) local_delay_.push_back(local_);
        packet(controls, frame_ + delay_frames_, local_);
        sent_ = true;
    }
    if (relay_ || remote_.empty() || !outgoing_.empty()) poll();
    if (state_ != State::playing) return false;
    const bool ready = !remote_.empty() && outgoing_.empty();
    if (log_) log_->input(frame_, ready, remote_.size(), outgoing_.size());
    if (!ready) return false;
    const auto other = remote_.front(); remote_.pop_front();
    if (relay_) { local_ = local_delay_.front(); local_delay_.pop_front(); }
    if ((other >> 16) != (local_ >> 16)) { end("GAME STATES DIFFER"); return false; }
    both = {}; both.player[host_ ? 0 : 1] = static_cast<uint16_t>(local_);
    both.player[host_ ? 1 : 0] = static_cast<uint16_t>(other);
    sent_ = false; ++frame_; return true;
}
void CoopLink::finish()
{
    if (relay_) relay_->drain();
}
}
