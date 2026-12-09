#include "coop_relay.h"
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include "coop_relay_dns.h"
#include <curl/curl.h>
#endif

namespace wwf {
namespace {
constexpr size_t max_message_bytes = 104;
}

struct CoopRelay::Shared {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Event> events;
    std::vector<uint8_t> pending;
    bool stopped = false, writing = false, doh = false;
    std::string stage;
#ifdef _WIN32
    CURLM *poller = nullptr;
    void run(const std::string &endpoint, bool host, uint32_t room, uint64_t signature, bool prefer_doh);
#endif

    void wake() {
#ifdef _WIN32
        if (poller) curl_multi_wakeup(poller);
#endif
        changed.notify_all();
    }
    void fail_locked(const char *why, Event::Kind kind = Event::error) {
        if (!stopped) events.push_back({kind, {}, why});
        stopped = true;
        wake();
    }
    void fail(const char *why, Event::Kind kind = Event::error) {
        std::lock_guard<std::mutex> lock(mutex);
        fail_locked(why, kind);
    }
    bool publish(Event event) {
        std::lock_guard<std::mutex> lock(mutex);
        // A peer can legally get more than twenty input frames ahead during a latency burst.
        if (events.size() >= 64) fail_locked("RELAY DATA OVERFLOW");
        if (stopped) return false;
        events.push_back(std::move(event));
        return true;
    }
};

#ifdef _WIN32
namespace {
std::string websocket_origin(std::string endpoint)
{
    const bool secure = endpoint.rfind("https://", 0) == 0;
    const size_t host_offset = secure ? 8 : 7;
    if (!secure && endpoint.rfind("http://127.0.0.1", 0) != 0) return {};
    if (!endpoint.empty() && endpoint.back() == '/') endpoint.pop_back();
    if (endpoint.size() <= host_offset || endpoint.find_first_of("/?#@ \\", host_offset) != std::string::npos)
        return {};
    if (!secure && endpoint.size() > 16 && endpoint[16] != ':') return {};
    return (secure ? "wss://" : "ws://") + endpoint.substr(host_offset);
}

const char *connection_error(CURLcode error)
{
    switch (error) {
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY: return "RELAY DNS LOOKUP FAILED";
    case CURLE_OPERATION_TIMEDOUT: return "RELAY CONNECTION TIMED OUT";
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CONNECT_ERROR: return "RELAY TLS FAILED";
    default: return "RELAY UNREACHABLE";
    }
}

bool try_other_resolver(CURLcode error)
{
    return error == CURLE_COULDNT_RESOLVE_HOST || error == CURLE_OPERATION_TIMEDOUT ||
        error == CURLE_COULDNT_CONNECT;
}
}

void CoopRelay::Shared::run(const std::string &endpoint, bool host, uint32_t room, uint64_t signature,
                            bool prefer_doh)
{
    auto set_stage = [this](const char *s) { std::lock_guard<std::mutex> lock(mutex); stage = s; };
    set_stage("address");
    static const bool initialized = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    if (!initialized) return fail("NETWORK UNAVAILABLE");
    const auto origin = websocket_origin(endpoint);
    if (origin.empty()) return fail("INVALID RELAY ADDRESS");
    char path[96];
    std::snprintf(path, sizeof(path), "/v1/%s/%u/%016llx", host ? "host" : "join", room,
                  static_cast<unsigned long long>(signature));
    const auto url = origin + path;
    const bool secure = origin.rfind("wss://", 0) == 0;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> failed_attempt(nullptr, curl_easy_cleanup);
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> socket(nullptr, curl_easy_cleanup);
    long status = 0;
    auto connect = [&](bool use_doh) {
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> resolved(nullptr, curl_slist_free_all);
        if (use_doh) {
            set_stage("HTTPS DNS lookup");
            const auto name = origin.substr(6);  // authority without wss://
            const auto colon = name.find(':');
            const auto host_name = name.substr(0, colon);
            const auto port = colon == std::string::npos ? "443" : name.substr(colon + 1);
            const auto started = std::chrono::steady_clock::now();
            const auto addresses = resolve_relay_addresses(host_name);
            std::fprintf(stderr, "Relay: HTTPS DNS returned %zu addresses in %.0f ms\n", addresses.size(),
                         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
            if (addresses.empty()) return CURLE_COULDNT_RESOLVE_HOST;
            auto rule = host_name + ":" + port + ":";
            for (size_t i = 0; i < addresses.size(); ++i) {
                if (i) rule += ',';
                rule += addresses[i];
            }
            resolved.reset(curl_slist_append(nullptr, rule.c_str()));
            if (!resolved) return CURLE_OUT_OF_MEMORY;
        }
        set_stage(use_doh ? "connect to resolved relay" : "connect with system DNS");
        socket.reset(curl_easy_init());
        status = 0;
        if (!socket) return CURLE_FAILED_INIT;
        auto *curl = socket.get();
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
        curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 2L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "WWF Private Co-op/1");
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, use_doh ? 6000L : 3000L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, use_doh ? 8000L : 5000L);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
            +[](void *data, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
                auto &shared = *static_cast<Shared *>(data);
                std::lock_guard<std::mutex> lock(shared.mutex);
                return shared.stopped ? 1 : 0;
            });
        if (!secure) curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
        if (resolved) {
            // Change only address resolution. The URL still supplies TLS SNI and the verified hostname.
            const auto configured = curl_easy_setopt(curl, CURLOPT_RESOLVE, resolved.get());
            if (configured != CURLE_OK) return configured;
        }
        const auto started = std::chrono::steady_clock::now();
        const auto error = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        curl_off_t dns = 0, tcp = 0, tls = 0;
        long os_error = 0;
        curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME_T, &dns);
        curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME_T, &tcp);
        curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME_T, &tls);
        curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &os_error);
        std::fprintf(stderr, "Relay: %s: %s, HTTP %ld, curl %d (%s), %.0f ms [DNS %.0f, TCP %.0f, TLS %.0f ms; OS %ld]\n",
                     host ? "host" : "join", use_doh ? "DNS over HTTPS" : "system DNS",
                     status, static_cast<int>(error), curl_easy_strerror(error),
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count(),
                     dns / 1000.0, tcp / 1000.0, tls / 1000.0, os_error);
        {
            std::lock_guard<std::mutex> lock(mutex);
            doh = use_doh;
        }
        return error;
    };
    const bool first_doh = secure && prefer_doh;
    auto error = connect(first_doh);
    if (secure && !status && try_other_resolver(error)) {
        // A timed-out system lookup may still be running. Destroying its handle
        // here can wait for the OS resolver and delay the independent fallback.
        failed_attempt = std::move(socket);
        error = connect(!first_doh);
    }
    if (status == 404) return fail(host ? "RELAY NOT FOUND" : "ROOM NOT FOUND", host ? Event::error : Event::missing);
    if (status == 409) return fail(host ? "CODE IN USE - TRY AGAIN" : "ROOM IS FULL", host ? Event::occupied : Event::error);
    if (status == 412) return fail("GAME VERSIONS DIFFER");
    if (status && status != 101) return fail("RELAY UNAVAILABLE");
    if (error != CURLE_OK) return fail(connection_error(error));
    if (status != 101) return fail("RELAY UNAVAILABLE");

    set_stage("websocket");
    auto *curl = socket.get();
    curl_socket_t descriptor = CURL_SOCKET_BAD;
    curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &descriptor);
    std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi(curl_multi_init(), curl_multi_cleanup);
    if (descriptor == CURL_SOCKET_BAD || !multi) return fail("RELAY UNREACHABLE");
    {
        std::lock_guard<std::mutex> lock(mutex);
        poller = multi.get();
    }
    struct ResetPoller {
        Shared &shared;
        ~ResetPoller() {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.poller = nullptr;
        }
    } reset{*this};
    std::vector<uint8_t> outgoing, incoming;
    size_t offset = 0;
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopped) break;
            if (outgoing.empty() && !pending.empty()) {
                outgoing.swap(pending);
                writing = true;
            }
        }
        if (!outgoing.empty()) {
            size_t sent = 0;
            error = curl_ws_send(curl, outgoing.data() + offset, outgoing.size() - offset, &sent, 0, CURLWS_BINARY);
            if (error != CURLE_OK && error != CURLE_AGAIN) break;
            offset += sent;
            if (error == CURLE_OK && offset == outgoing.size()) {
                offset = 0;
                outgoing.clear();
                std::lock_guard<std::mutex> lock(mutex);
                writing = false;
                changed.notify_all();
            }
        }

        uint8_t chunk[max_message_bytes];
        size_t count = 0;
        const curl_ws_frame *meta = nullptr;
        error = curl_ws_recv(curl, chunk, sizeof(chunk), &count, &meta);
        if (error == CURLE_AGAIN) {
            bool pending_write;
            {
                std::lock_guard<std::mutex> lock(mutex);
                pending_write = !pending.empty();
            }
            if (pending_write && outgoing.empty()) continue;
            const short interest = CURL_WAIT_POLLIN | (!outgoing.empty() ? CURL_WAIT_POLLOUT : 0);
            curl_waitfd wait{descriptor, interest, 0};
            if (curl_multi_poll(multi.get(), &wait, 1, 1000, nullptr) != CURLM_OK) break;
            continue;
        }
        if (error != CURLE_OK || meta->flags & CURLWS_CLOSE) break;
        if (meta->flags & (CURLWS_PING | CURLWS_PONG)) continue;
        if (incoming.size() + count + meta->bytesleft > max_message_bytes)
            return fail("INVALID RELAY DATA");
        incoming.insert(incoming.end(), chunk, chunk + count);
        if (meta->bytesleft || (meta->flags & CURLWS_CONT)) continue;

        Event event{};
        event.arrived = std::chrono::steady_clock::now();
        if ((meta->flags & CURLWS_BINARY) && !incoming.empty() && incoming.size() % 13 == 0) {
            event.kind = Event::packet;
            event.bytes.swap(incoming);
        } else if (meta->flags & CURLWS_TEXT) {
            const std::string text(incoming.begin(), incoming.end());
            if (text == "WAIT") event.kind = Event::waiting;
            else if (text == "READY") event.kind = Event::ready;
            else return fail("INVALID RELAY DATA");
        } else return fail("INVALID RELAY DATA");
        incoming.clear();
        if (!publish(std::move(event))) break;
    }
    size_t ignored = 0;
    curl_ws_send(curl, nullptr, 0, &ignored, 0, CURLWS_CLOSE);
    fail("PLAYER DISCONNECTED");
}
#endif

CoopRelay::CoopRelay(const std::string &endpoint, bool host, uint32_t room, uint64_t signature, bool prefer_doh)
    : io_(std::make_shared<Shared>())
{
#ifdef _WIN32
    std::thread([io = io_, endpoint, host, room, signature, prefer_doh] {
        io->run(endpoint, host, room, signature, prefer_doh);
    }).detach();
#else
    io_->fail("ONLINE REQUIRES WINDOWS");
#endif
}
CoopRelay::~CoopRelay()
{
    std::lock_guard<std::mutex> lock(io_->mutex);
    io_->stopped = true;
    io_->wake();
}
bool CoopRelay::used_doh()
{
    std::lock_guard<std::mutex> lock(io_->mutex);
    return io_->doh;
}
std::string CoopRelay::last_stage()
{
    std::lock_guard<std::mutex> lock(io_->mutex);
    return io_->stage;
}
bool CoopRelay::next(Event &event)
{
    std::lock_guard<std::mutex> lock(io_->mutex);
    if (io_->events.empty()) return false;
    event = std::move(io_->events.front());
    io_->events.pop_front();
    return true;
}
void CoopRelay::send(std::vector<uint8_t> &bytes)
{
    std::lock_guard<std::mutex> lock(io_->mutex);
    if (!io_->stopped) {
        // Keep the next packet in the caller's queue while the sender has a full WebSocket message.
        if (io_->pending.size() + bytes.size() > max_message_bytes) return;
        io_->pending.insert(io_->pending.end(), bytes.begin(), bytes.end());
    }
    bytes.clear();
    io_->wake();
}
void CoopRelay::drain()
{
    std::unique_lock<std::mutex> lock(io_->mutex);
    io_->changed.wait_for(lock, std::chrono::seconds(2), [this] {
        return io_->stopped || (io_->pending.empty() && !io_->writing);
    });
}
}
