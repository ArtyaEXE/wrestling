#include "coop_relay.h"
#include <condition_variable>
#include <cstdio>
#include <cwchar>
#include <deque>
#include <mutex>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#endif

namespace wwf {
struct CoopRelay::Shared {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Event> events;
    std::vector<uint8_t> pending;
    bool stopped = false;
    bool writing = false;

    void fail_locked(const char *why, Event::Kind kind = Event::error) {
        if (!stopped) events.push_back({kind, {}, why});
        stopped = true;
        changed.notify_all();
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
#ifdef _WIN32
    void run(const std::string &endpoint, bool host, uint32_t room, uint64_t signature);
#endif
};

#ifdef _WIN32
namespace {
struct HttpHandle {
    HINTERNET value;
    ~HttpHandle() { if (value) WinHttpCloseHandle(value); }
};
std::vector<std::wstring> parse_ipv4_answers(const std::string &body)
{
    std::vector<std::wstring> addresses;
    const winrt::Windows::Data::Json::JsonObject json =
        winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(body));
    if (json.GetNamedNumber(L"Status") != 0 || !json.HasKey(L"Answer")) return addresses;
    for (const auto &item : json.GetNamedArray(L"Answer")) {
        const auto answer = item.GetObject();
        if (answer.GetNamedNumber(L"type") != 1) continue;
        const auto ip = answer.GetNamedString(L"data");
        IN_ADDR addr{};
        if (InetPtonW(AF_INET, ip.c_str(), &addr) == 1) addresses.emplace_back(ip.c_str());
        if (addresses.size() == 4) break;
    }
    return addresses;
}
std::vector<std::wstring> resolve_public_relay(HINTERNET session, const std::wstring &domain)
{
    const std::wstring suffix = L".workers.dev";
    if (domain.size() <= suffix.size() || domain.compare(domain.size()-suffix.size(), suffix.size(), suffix) ||
        domain.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != domain.npos)
        return {};
    const auto path = L"/resolve?type=A&name=" + domain;
    HttpHandle conn{WinHttpConnect(session, L"dns.google", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!conn.value) return {};
    HttpHandle req{WinHttpOpenRequest(conn.value, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!req.value || !WinHttpSendRequest(req.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0)
        || !WinHttpReceiveResponse(req.value, nullptr)) return {};
    DWORD status = 0, length = sizeof(status);
    if (!WinHttpQueryHeaders(req.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &status, &length, nullptr) || status != 200) return {};
    std::string body;
    char chunk[2048];
    DWORD count = 0;
    do {
        if (!WinHttpReadData(req.value, chunk, sizeof(chunk), &count) || body.size()+count > 32768) return {};
        body.append(chunk, count);
    } while (count);
    try {
        winrt::init_apartment();
        struct Apartment { ~Apartment() { winrt::uninit_apartment(); } } apartment;
        return parse_ipv4_answers(body);
    } catch (const winrt::hresult_error &) { return {}; }
}
DWORD send_upgrade(HttpHandle &request, HINTERNET connection, const wchar_t *path, bool secure,
                   const std::wstring &resolution = {})
{
    if (request.value) WinHttpCloseHandle(request.value);
    request.value = WinHttpOpenRequest(connection, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request.value) return GetLastError();
    // Only the DNS lookup is overridden. WinHTTP retains the original TLS and HTTP hostname.
    if (!resolution.empty() && !WinHttpSetOption(request.value, WINHTTP_OPTION_RESOLUTION_HOSTNAME,
            const_cast<wchar_t *>(resolution.c_str()), static_cast<DWORD>(resolution.size()*sizeof(wchar_t))))
        return GetLastError();
    if (!WinHttpSetOption(request.value, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) ||
        !WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0))
        return GetLastError();
    return ERROR_SUCCESS;
}
void log_http_error(const char *operation)
{
    const DWORD code = GetLastError();
    std::fprintf(stderr, "Relay: %s failed (WinHTTP %lu)\n", operation, code);
}
}

void CoopRelay::Shared::run(const std::string &endpoint, bool host, uint32_t room, uint64_t signature)
{
    const std::wstring url(endpoint.begin(), endpoint.end());
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || !parts.dwHostNameLength ||
        parts.dwUrlPathLength > 1 || parts.dwExtraInfoLength)
        return fail("INVALID RELAY ADDRESS");
    const std::wstring domain(parts.lpszHostName, parts.dwHostNameLength);
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if (!secure && !(parts.nScheme == INTERNET_SCHEME_HTTP && domain == L"127.0.0.1"))
        return fail("RELAY REQUIRES HTTPS");

    HttpHandle session{WinHttpOpen(L"WWF Private Co-op/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.value) return fail("RELAY UNAVAILABLE");
    WinHttpSetTimeouts(session.value, 7000, 7000, 7000, 10000);
    HttpHandle conn{WinHttpConnect(session.value, domain.c_str(), parts.nPort, 0)};
    if (!conn.value) return fail("RELAY UNREACHABLE");
    wchar_t path[96]{};
    std::swprintf(path, 96, L"/v1/%ls/%u/%016llx", host ? L"host" : L"join", room,
                  static_cast<unsigned long long>(signature));
    HttpHandle request{};
    DWORD send_error = send_upgrade(request, conn.value, path, secure);
    if (secure && (send_error == ERROR_WINHTTP_NAME_NOT_RESOLVED || send_error == ERROR_WINHTTP_TIMEOUT)) {
        const auto addresses = resolve_public_relay(session.value, domain);
        std::fprintf(stderr, "Relay: system lookup or connection failed (%lu); DNS over HTTPS returned %zu addresses\n",
                     send_error, addresses.size());
        for (const auto &address : addresses) {
            send_error = send_upgrade(request, conn.value, path, secure, address);
            if (!send_error || send_error == ERROR_WINHTTP_SECURE_FAILURE) break;
        }
    }
    if (send_error) {
        std::fprintf(stderr, "Relay: send upgrade request failed (WinHTTP %lu)\n", send_error);
        return fail("RELAY UNREACHABLE");
    }
    if (!WinHttpReceiveResponse(request.value, nullptr)) {
        log_http_error("receive upgrade response");
        return fail("RELAY UNREACHABLE");
    }
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &status, &size, nullptr)) return fail("RELAY UNREACHABLE");
    if (status != 101) {
        wchar_t ray[96]{};
        DWORD length = sizeof(ray);
        WinHttpQueryHeaders(request.value, WINHTTP_QUERY_CUSTOM, L"cf-ray", ray, &length, nullptr);
        std::fprintf(stderr, "Relay: upgrade returned HTTP %lu (CF-Ray %ls)\n", status, ray);
    }
    if (status == 404) return fail(host ? "RELAY NOT FOUND" : "ROOM NOT FOUND", host ? Event::error : Event::missing);
    if (status == 409) return fail(host ? "CODE IN USE - TRY AGAIN" : "ROOM IS FULL", host ? Event::occupied : Event::error);
    if (status == 412) return fail("GAME VERSIONS DIFFER");
    if (status != 101) return fail("RELAY UNAVAILABLE");
    HttpHandle ws{WinHttpWebSocketCompleteUpgrade(request.value, 0)};
    if (!ws.value) {
        log_http_error("complete WebSocket upgrade");
        return fail("RELAY UNREACHABLE");
    }

    std::thread sender([this, &ws] {
        std::unique_lock<std::mutex> lock(mutex);
        for (;;) {
            changed.wait(lock, [this] { return stopped || !pending.empty(); });
            if (stopped) break;
            std::vector<uint8_t> bytes;
            pending.swap(bytes);
            writing = true;
            lock.unlock();
            const auto result = WinHttpWebSocketSend(ws.value, WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,
                                                     bytes.data(), static_cast<DWORD>(bytes.size()));
            lock.lock();
            writing = false;
            changed.notify_all();
            if (result) { fail_locked("RELAY DISCONNECTED"); break; }
        }
        lock.unlock();
        WinHttpWebSocketShutdown(ws.value, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
    });
    std::vector<uint8_t> frame;
    for (;;) {
        uint8_t chunk[104];
        DWORD count = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
        const DWORD error = WinHttpWebSocketReceive(ws.value, chunk, sizeof(chunk), &count, &type);
        if (error) {
            std::fprintf(stderr, "Relay: WebSocket receive failed (WinHTTP %lu)\n", error);
            break;
        }
        if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) break;
        if (frame.size() + count > sizeof(chunk)) { fail("INVALID RELAY DATA"); break; }
        frame.insert(frame.end(), chunk, chunk + count);
        if (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE ||
            type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE) continue;
        Event event{};
        event.arrived = std::chrono::steady_clock::now();
        if (type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE && !frame.empty() && frame.size()%13 == 0) {
            event.kind = Event::packet;
            event.bytes.swap(frame);
        } else if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
            std::string text(frame.begin(), frame.end());
            if (text == "WAIT") event.kind = Event::waiting;
            else if (text == "READY") event.kind = Event::ready;
            else { fail("INVALID RELAY DATA"); break; }
        } else { fail("INVALID RELAY DATA"); break; }
        frame.clear();
        if (!publish(std::move(event))) break;
    }
    fail("PLAYER DISCONNECTED");
    sender.join();
}
#endif

CoopRelay::CoopRelay(const std::string &endpoint, bool host, uint32_t room, uint64_t signature)
    : io_(std::make_shared<Shared>())
{
#ifdef _WIN32
    std::thread([io = io_, endpoint, host, room, signature] { io->run(endpoint, host, room, signature); }).detach();
#else
    io_->fail("ONLINE REQUIRES WINDOWS");
#endif
}
CoopRelay::~CoopRelay()
{
    std::lock_guard<std::mutex> lock(io_->mutex);
    io_->stopped = true;
    io_->changed.notify_all();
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
        if (io_->pending.size() + bytes.size() > 104) return;
        io_->pending.insert(io_->pending.end(), bytes.begin(), bytes.end());
    }
    bytes.clear();
    io_->changed.notify_one();
}
void CoopRelay::drain()
{
    std::unique_lock<std::mutex> lock(io_->mutex);
    io_->changed.wait_for(lock, std::chrono::seconds(2), [this] {
        return io_->stopped || (io_->pending.empty() && !io_->writing);
    });
}
}
