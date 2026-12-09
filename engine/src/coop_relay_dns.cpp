#include "coop_relay_dns.h"
#include <cstdio>
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace wwf {
namespace {
struct HttpHandle {
    HINTERNET value;
    ~HttpHandle() { if (value) WinHttpCloseHandle(value); }
};

std::vector<std::string> dns_error(const char *operation)
{
    const auto error = GetLastError();
    std::fprintf(stderr, "Relay: HTTPS DNS %s failed (WinHTTP %lu)\n", operation, error);
    return {};
}
}

std::vector<std::string> resolve_relay_addresses(const std::string &host)
{
    const std::string suffix = ".workers.dev";
    if (host.size() <= suffix.size() || host.compare(host.size() - suffix.size(), suffix.size(), suffix) ||
        host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != host.npos)
        return {};

    const auto path = L"/resolve?type=A&name=" + std::wstring(host.begin(), host.end());
    HttpHandle session{WinHttpOpen(L"WWF Relay DNS/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.value) return dns_error("session");
    WinHttpSetTimeouts(session.value, 3000, 3000, 3000, 4000);
    HttpHandle connection{WinHttpConnect(session.value, L"dns.google", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.value) return dns_error("connect");
    HttpHandle request{WinHttpOpenRequest(connection.value, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!request.value) return dns_error("request");
    if (!WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0))
        return dns_error("send");
    if (!WinHttpReceiveResponse(request.value, nullptr)) return dns_error("response");
    DWORD status = 0, length = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &status, &length, nullptr)) return dns_error("HTTP status");
    if (status != 200) {
        std::fprintf(stderr, "Relay: HTTPS DNS returned HTTP %lu\n", status);
        return {};
    }
    std::string body;
    char chunk[2048];
    DWORD count = 0;
    do {
        if (!WinHttpReadData(request.value, chunk, sizeof(chunk), &count)) return dns_error("read");
        if (body.size() + count > 32768) return {};
        body.append(chunk, count);
    } while (count);
    try {
        // The game runs this resolver on its relay worker, outside the SDL thread.
        winrt::init_apartment();
        struct Apartment { ~Apartment() { winrt::uninit_apartment(); } } apartment;
        using namespace winrt::Windows::Data::Json;
        // Release the factory with this apartment rather than caching it across
        // the separate host and join workers used for automatic pairing.
        const auto parser = winrt::get_activation_factory<IJsonObjectStatics>(winrt::name_of<JsonObject>());
        const auto json = parser.Parse(winrt::to_hstring(body));
        std::vector<std::string> addresses;
        if (json.GetNamedNumber(L"Status") != 0 || !json.HasKey(L"Answer")) return addresses;
        for (const auto &item : json.GetNamedArray(L"Answer")) {
            const auto answer = item.GetObject();
            if (answer.GetNamedNumber(L"type") != 1) continue;
            const auto ip = answer.GetNamedString(L"data");
            IN_ADDR address{};
            if (InetPtonW(AF_INET, ip.c_str(), &address) == 1) addresses.push_back(winrt::to_string(ip));
            if (addresses.size() == 4) break;
        }
        return addresses;
    } catch (const winrt::hresult_error &) {
        std::fprintf(stderr, "Relay: invalid HTTPS DNS answer\n");
        return {};
    }
}
}
