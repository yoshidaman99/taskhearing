// th_gcal: the only TaskHearing program that goes on the internet, and only to Google Calendar.
// TaskHearing.exe starts it; you can also run it yourself.
//
//   th_gcal status        connected? which calendar, last sync and its result
//   th_gcal connect       opens Google's sign-in in your browser (the OAuth client id and secret
//                         are saved first by Settings > Calendar > Google Calendar)
//   th_gcal sync          one two-way sync (src/gcal/gcal.h says what crosses)
//   th_gcal disconnect    signs out at Google and forgets what was synced (events stay here)
//
// --data DIR uses another data folder (default %LOCALAPPDATA%\TaskHearing).
// The last line printed is "OK: ..." or "ERROR: ...", for the app.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <cstdio>
#include <string>
#include <vector>

#include "gcal/gcal.h"
#include "laya/files.h"

using namespace th;

namespace {

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// HTTPS with WinHTTP (Windows' own TLS; nothing extra to ship). Only Google hosts are allowed.
gcal::HttpResponse https(const std::string& method, const std::string& url, const std::string& headers, const std::string& body) {
    gcal::HttpResponse out;
    const std::string prefix = "https://";
    if (url.rfind(prefix, 0) != 0) return out;
    const auto slash = url.find('/', prefix.size());
    const std::string host = url.substr(prefix.size(), slash - prefix.size());
    const std::string path = slash == std::string::npos ? "/" : url.substr(slash);
    if (host != "oauth2.googleapis.com" && host != "www.googleapis.com") return out;

    HINTERNET ses = WinHttpOpen(L"TaskHearing-Calendar/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return out;
    WinHttpSetTimeouts(ses, 10000, 10000, 20000, 30000);
    HINTERNET con = WinHttpConnect(ses, wide(host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, wide(method).c_str(), wide(path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                        : nullptr;
    if (req) {
        const std::wstring h = wide(headers);
        const BOOL sent = WinHttpSendRequest(req, h.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : h.c_str(), h.empty() ? 0 : static_cast<DWORD>(-1L),
                                             body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                                             static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
        if (sent && WinHttpReceiveResponse(req, nullptr)) {
            DWORD code = 0, len = sizeof(code);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len,
                                WINHTTP_NO_HEADER_INDEX);
            out.status = static_cast<int>(code);
            for (DWORD avail = 0; WinHttpQueryDataAvailable(req, &avail) && avail > 0;) {
                std::string chunk(avail, '\0');
                DWORD got = 0;
                if (!WinHttpReadData(req, chunk.data(), avail, &got) || got == 0) break;
                out.body.append(chunk.data(), got);
            }
        }
        WinHttpCloseHandle(req);
    }
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return out;
}

std::string base64url(const unsigned char* p, std::size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string o;
    for (std::size_t i = 0; i < n; i += 3) {
        const unsigned v = (p[i] << 16) | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        o += t[(v >> 18) & 63];
        o += t[(v >> 12) & 63];
        if (i + 1 < n) o += t[(v >> 6) & 63];
        if (i + 2 < n) o += t[v & 63];
    }
    return o;
}

std::string random_token(std::size_t bytes) {
    std::vector<unsigned char> b(bytes);
    BCryptGenRandom(nullptr, b.data(), static_cast<ULONG>(b.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return base64url(b.data(), b.size());
}

std::string sha256_b64url(const std::string& s) {
    unsigned char h[32] = {};
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(s.data())), static_cast<ULONG>(s.size()), h, 32);
    return base64url(h, 32);
}

std::string query_param(const std::string& q, const std::string& key) {
    const std::string k = key + "=";
    for (std::size_t p = 0; p < q.size();) {
        const auto amp = q.find('&', p);
        const std::string part = q.substr(p, amp == std::string::npos ? std::string::npos : amp - p);
        if (part.rfind(k, 0) == 0) {
            std::string v, enc = part.substr(k.size());
            for (std::size_t i = 0; i < enc.size(); ++i) {
                if (enc[i] == '%' && i + 2 < enc.size()) {
                    v += static_cast<char>(std::strtol(enc.substr(i + 1, 2).c_str(), nullptr, 16));
                    i += 2;
                } else v += enc[i] == '+' ? ' ' : enc[i];
            }
            return v;
        }
        if (amp == std::string::npos) break;
        p = amp + 1;
    }
    return {};
}

// Google's "installed app" sign-in: the browser comes back to http://127.0.0.1:<port>/ with a code.
bool connect(gcal::Sync& sync, std::string& error) {
    if (sync.get("client_id").empty() || sync.get("client_secret").empty()) {
        error = "save your Google OAuth client id and secret first (Settings > Calendar)";
        return false;
    }
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // only this computer can answer
    a.sin_port = 0;
    int alen = sizeof(a);
    if (ls == INVALID_SOCKET || bind(ls, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(ls, 4) != 0 ||
        getsockname(ls, reinterpret_cast<sockaddr*>(&a), &alen) != 0) {
        error = "couldn't open a local port for the sign-in";
        return false;
    }
    const std::string redirect = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port)) + "/";
    const std::string verifier = random_token(48), state = random_token(16);
    const std::string url = sync.auth_url(redirect, sha256_b64url(verifier), state);
    std::printf("Opening Google sign-in in your browser...\n");
    std::fflush(stdout);
    ShellExecuteW(nullptr, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);

    std::string code;
    const ULONGLONG deadline = GetTickCount64() + 5 * 60 * 1000;
    while (code.empty() && GetTickCount64() < deadline) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(ls, &set);
        timeval tv{1, 0};
        if (select(0, &set, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET c = accept(ls, nullptr, nullptr);
        if (c == INVALID_SOCKET) continue;
        char buf[8192];
        const int n = recv(c, buf, sizeof(buf) - 1, 0);
        std::string req(buf, n > 0 ? static_cast<std::size_t>(n) : 0);
        std::string q;
        if (req.rfind("GET /?", 0) == 0) q = req.substr(6, req.find(' ', 6) - 6);
        std::string page;
        if (query_param(q, "state") != state) {
            page = "<p>Not a TaskHearing sign-in.</p>";
        } else if (!query_param(q, "error").empty()) {
            error = "you cancelled the sign-in (" + query_param(q, "error") + ")";
            page = "<p>Sign-in cancelled. You can close this tab.</p>";
            code = "-";
        } else {
            code = query_param(q, "code");
            page = "<p>TaskHearing is connected to Google Calendar. You can close this tab.</p>";
        }
        const std::string html = "<!doctype html><meta charset=utf-8><title>TaskHearing</title><body style=\"font:16px Segoe UI;margin:3em\">" + page;
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                                 std::to_string(html.size()) + "\r\n\r\n" + html;
        send(c, resp.data(), static_cast<int>(resp.size()), 0);
        closesocket(c);
    }
    closesocket(ls);
    WSACleanup();
    if (code.empty()) {
        error = "no answer from the browser in 5 minutes";
        return false;
    }
    if (code == "-") return false;
    return sync.finish_auth(code, verifier, redirect, error);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::string cmd;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--data" && i + 1 < argc) _wputenv_s(L"TASKHEARING_DATA", argv[++i]);
        else cmd = utf8(a);
    }
    tasks::Planner planner;
    std::string error;
    if (!planner.open(laya::data_root() / "data" / "taskhearing.db", error)) {
        std::printf("ERROR: %s\n", error.c_str());
        return 2;
    }
    gcal::Sync sync(planner, https);
    if (!sync.init(error)) {
        std::printf("ERROR: %s\n", error.c_str());
        return 2;
    }
    if (cmd == "status") {
        std::printf("Connected: %s\nCalendar: %s\nTime zone: %s\nLast sync: %s\nOK: %s\n", sync.connected() ? "yes" : "no",
                    sync.get("account").c_str(), sync.get("time_zone").c_str(), sync.get("last_sync").c_str(), sync.get("last_result").c_str());
        return 0;
    }
    if (cmd == "connect") {
        if (!connect(sync, error)) {
            std::printf("ERROR: %s\n", error.c_str());
            return 1;
        }
        const auto r = sync.run();  // first sync right away
        std::printf("%s: connected. %s\n", r.ok ? "OK" : "ERROR", r.summary().c_str());
        return r.ok ? 0 : 1;
    }
    if (cmd == "sync") {
        const auto r = sync.run();
        std::printf("%s: %s\n", r.ok ? "OK" : "ERROR", r.summary().c_str());
        return r.ok ? 0 : 1;
    }
    if (cmd == "disconnect") {
        sync.disconnect();
        std::printf("OK: disconnected from Google Calendar\n");
        return 0;
    }
    std::printf("usage: th_gcal [--data DIR] status | connect | sync | disconnect\nERROR: unknown command\n");
    return 2;
}
