#include "platform/win_http.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace win_http {
namespace {

struct ScopedInternet {
    HINTERNET h = nullptr;
    ~ScopedInternet() {
        if (h) ::WinHttpCloseHandle(h);
    }
    ScopedInternet() = default;
    ScopedInternet(const ScopedInternet&) = delete;
    ScopedInternet& operator=(const ScopedInternet&) = delete;
};

std::string formatWinError(DWORD err, const char* stage) {
    wchar_t buf[512]{};
    const DWORD n = ::FormatMessageW(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_IGNORE_INSERTS,
        ::GetModuleHandleW(L"winhttp.dll"),
        err,
        0,
        buf,
        512,
        nullptr);
    std::string msg = std::string(stage) + " (err=" + std::to_string(err) + ")";
    if (n > 0) {
        const int u8Len = ::WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
        if (u8Len > 0) {
            std::string utf8(static_cast<size_t>(u8Len), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), utf8.data(), u8Len, nullptr, nullptr);
            while (!utf8.empty() && (utf8.back() == '\r' || utf8.back() == '\n' || utf8.back() == ' ')) {
                utf8.pop_back();
            }
            if (!utf8.empty()) {
                msg += ": " + utf8;
            }
        }
    }
    return msg;
}

}  // namespace

HttpResponse request(
    const std::wstring& method,
    const std::wstring& url,
    const std::string& body,
    const std::wstring& contentType,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders,
    int timeoutMs) {
    HttpResponse resp;
    if (url.empty()) {
        resp.error = "API URL 不能为空";
        return resp;
    }

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = 1;
    uc.dwHostNameLength = 1;
    uc.dwUrlPathLength = 1;
    uc.dwExtraInfoLength = 1;

    if (!::WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        resp.error = formatWinError(::GetLastError(), "无效的 API URL");
        return resp;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path;
    if (uc.lpszUrlPath && uc.dwUrlPathLength > 0) {
        path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    }
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (path.empty()) path = L"/";

    const bool isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    const INTERNET_PORT port = uc.nPort;
    const std::wstring verb = method.empty() ? L"GET" : method;

    ScopedInternet session;
    session.h = ::WinHttpOpen(L"WhitePin/1.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        session.h = ::WinHttpOpen(L"WhitePin/1.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session.h) {
        resp.error = formatWinError(::GetLastError(), "WinHttpOpen 失败");
        return resp;
    }

    const int tm = std::clamp(timeoutMs, 2000, 120000);
    ::WinHttpSetTimeouts(session.h, 8000, 8000, tm, tm);

    ScopedInternet conn;
    conn.h = ::WinHttpConnect(session.h, host.c_str(), port, 0);
    if (!conn.h) {
        resp.error = formatWinError(::GetLastError(), "连接服务器失败");
        return resp;
    }

    const DWORD flags = isHttps ? WINHTTP_FLAG_SECURE : 0;
    ScopedInternet req;
    req.h = ::WinHttpOpenRequest(
        conn.h,
        verb.c_str(),
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        flags);
    if (!req.h) {
        resp.error = formatWinError(::GetLastError(), "创建请求失败");
        return resp;
    }

    if (!contentType.empty() && verb != L"GET") {
        const std::wstring ctHeader = L"Content-Type: " + contentType + L"\r\n";
        ::WinHttpAddRequestHeaders(req.h, ctHeader.c_str(), static_cast<DWORD>(ctHeader.size()),
                                   WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }
    for (const auto& kv : extraHeaders) {
        if (kv.first.empty()) continue;
        const std::wstring hLine = kv.first + L": " + kv.second + L"\r\n";
        ::WinHttpAddRequestHeaders(req.h, hLine.c_str(), static_cast<DWORD>(hLine.size()),
                                   WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    const bool sendBody = (verb != L"GET" && !body.empty());
    const DWORD bodyBytes = sendBody ? static_cast<DWORD>(body.size()) : 0;
    LPVOID bodyPtr = sendBody ? const_cast<char*>(body.data()) : WINHTTP_NO_REQUEST_DATA;
    if (!::WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, bodyPtr, bodyBytes, bodyBytes, 0)) {
        resp.error = formatWinError(::GetLastError(), "发送网络请求失败");
        return resp;
    }

    if (!::WinHttpReceiveResponse(req.h, nullptr)) {
        resp.error = formatWinError(::GetLastError(), "接收服务器响应失败");
        return resp;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    ::WinHttpQueryHeaders(
        req.h,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX);
    resp.statusCode = static_cast<int>(status);

    constexpr size_t kMaxResponseBytes = 4u * 1024u * 1024u;
    while (resp.body.size() < kMaxResponseBytes) {
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(req.h, &avail)) {
            resp.error = formatWinError(::GetLastError(), "读取响应失败");
            return resp;
        }
        if (avail == 0) break;

        const size_t toRead = std::min<size_t>(avail, kMaxResponseBytes - resp.body.size());
        const size_t oldSize = resp.body.size();
        resp.body.resize(oldSize + toRead);
        DWORD readBytes = 0;
        if (!::WinHttpReadData(req.h, resp.body.data() + oldSize, static_cast<DWORD>(toRead), &readBytes)) {
            resp.body.resize(oldSize);
            resp.error = formatWinError(::GetLastError(), "读取响应数据失败");
            return resp;
        }
        resp.body.resize(oldSize + readBytes);
        if (readBytes == 0) break;
    }

    return resp;
}

HttpResponse post(
    const std::wstring& url,
    const std::string& body,
    const std::wstring& contentType,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders,
    int timeoutMs) {
    return request(L"POST", url, body, contentType, extraHeaders, timeoutMs);
}

HttpResponse get(
    const std::wstring& url,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders,
    int timeoutMs) {
    return request(L"GET", url, {}, {}, extraHeaders, timeoutMs);
}

ProbeResult probeUrl(const std::wstring& url, int timeoutMs) {
    ProbeResult pr;
    if (url.empty()) return pr;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = 1;
    uc.dwHostNameLength = 1;
    uc.dwUrlPathLength = 1;
    uc.dwExtraInfoLength = 1;
    if (!::WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        return pr;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path;
    if (uc.lpszUrlPath && uc.dwUrlPathLength > 0) {
        path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    }
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (path.empty()) path = L"/";

    ScopedInternet session;
    session.h = ::WinHttpOpen(L"WhitePin/1.3", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        session.h = ::WinHttpOpen(L"WhitePin/1.3", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session.h) return pr;

    const int tm = std::clamp(timeoutMs, 1000, 15000);
    ::WinHttpSetTimeouts(session.h, tm, tm, tm, tm);

    ScopedInternet conn;
    conn.h = ::WinHttpConnect(session.h, host.c_str(), uc.nPort, 0);
    if (!conn.h) return pr;

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    ScopedInternet req;
    req.h = ::WinHttpOpenRequest(
        conn.h, L"GET", path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req.h) return pr;

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));
    const std::wstring rangeHdr = L"Range: bytes=0-0\r\n";
    ::WinHttpAddRequestHeaders(req.h, rangeHdr.c_str(), static_cast<DWORD>(rangeHdr.size()),
                               WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    const auto t0 = std::chrono::steady_clock::now();
    if (!::WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                              WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        return pr;
    }
    if (!::WinHttpReceiveResponse(req.h, nullptr)) {
        return pr;
    }
    const auto t1 = std::chrono::steady_clock::now();

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    ::WinHttpQueryHeaders(
        req.h,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX);
    pr.statusCode = static_cast<int>(status);
    pr.latencyMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());
    pr.ok = (pr.statusCode == 200 || pr.statusCode == 206);
    return pr;
}

DownloadResult downloadToFile(
    const std::wstring& url,
    const std::wstring& destPath,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders,
    ProgressCallback onProgress,
    const std::atomic<bool>* cancelFlag,
    int timeoutMs) {
    DownloadResult res;
    if (url.empty() || destPath.empty()) {
        res.error = "下载地址或保存路径为空";
        return res;
    }

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = 1;
    uc.dwHostNameLength = 1;
    uc.dwUrlPathLength = 1;
    uc.dwExtraInfoLength = 1;
    if (!::WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        res.error = formatWinError(::GetLastError(), "无效的下载地址");
        return res;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path;
    if (uc.lpszUrlPath && uc.dwUrlPathLength > 0) {
        path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    }
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (path.empty()) path = L"/";

    ScopedInternet session;
    session.h = ::WinHttpOpen(L"WhitePin/1.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        session.h = ::WinHttpOpen(L"WhitePin/1.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session.h) {
        res.error = formatWinError(::GetLastError(), "WinHttpOpen 失败");
        return res;
    }

    const int tm = std::clamp(timeoutMs, 5000, 300000);
    ::WinHttpSetTimeouts(session.h, 10000, 10000, tm, tm);

    ScopedInternet conn;
    conn.h = ::WinHttpConnect(session.h, host.c_str(), uc.nPort, 0);
    if (!conn.h) {
        res.error = formatWinError(::GetLastError(), "连接下载服务器失败");
        return res;
    }

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    ScopedInternet req;
    req.h = ::WinHttpOpenRequest(
        conn.h,
        L"GET",
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        flags);
    if (!req.h) {
        res.error = formatWinError(::GetLastError(), "创建下载请求失败");
        return res;
    }

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    for (const auto& kv : extraHeaders) {
        if (kv.first.empty()) continue;
        const std::wstring hLine = kv.first + L": " + kv.second + L"\r\n";
        ::WinHttpAddRequestHeaders(req.h, hLine.c_str(), static_cast<DWORD>(hLine.size()),
                                   WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    if (!::WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                              WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        res.error = formatWinError(::GetLastError(), "发送下载请求失败");
        return res;
    }
    if (!::WinHttpReceiveResponse(req.h, nullptr)) {
        res.error = formatWinError(::GetLastError(), "接收下载响应失败");
        return res;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    ::WinHttpQueryHeaders(
        req.h,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX);
    res.statusCode = static_cast<int>(status);

    DWORD finalUrlBytes = 0;
    ::WinHttpQueryOption(req.h, WINHTTP_OPTION_URL, nullptr, &finalUrlBytes);
    if (finalUrlBytes > sizeof(wchar_t)) {
        std::wstring wFinal(finalUrlBytes / sizeof(wchar_t), L'\0');
        if (::WinHttpQueryOption(req.h, WINHTTP_OPTION_URL, wFinal.data(), &finalUrlBytes)) {
            while (!wFinal.empty() && wFinal.back() == L'\0') wFinal.pop_back();
            const int u8Len = ::WideCharToMultiByte(CP_UTF8, 0, wFinal.c_str(), -1, nullptr, 0, nullptr, nullptr);
            if (u8Len > 1) {
                res.finalUrl.resize(static_cast<size_t>(u8Len - 1));
                ::WideCharToMultiByte(CP_UTF8, 0, wFinal.c_str(), -1, res.finalUrl.data(), u8Len, nullptr, nullptr);
            }
        }
    }

    if (res.statusCode < 200 || res.statusCode >= 300) {
        res.error = "HTTP 状态码 " + std::to_string(res.statusCode);
        return res;
    }

    uint64_t totalBytes = 0;
    wchar_t clBuf[64]{};
    DWORD clBytes = sizeof(clBuf);
    if (::WinHttpQueryHeaders(
            req.h,
            WINHTTP_QUERY_CONTENT_LENGTH,
            WINHTTP_HEADER_NAME_BY_INDEX,
            clBuf,
            &clBytes,
            WINHTTP_NO_HEADER_INDEX)) {
        totalBytes = _wcstoui64(clBuf, nullptr, 10);
    }

    namespace fs = std::filesystem;
    const fs::path finalPath(destPath);
    const fs::path partPath(destPath + L".part");
    std::error_code ec;
    if (!finalPath.parent_path().empty()) {
        fs::create_directories(finalPath.parent_path(), ec);
    }

    std::ofstream out(partPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        res.error = "无法写入目标文件";
        return res;
    }

    std::vector<char> chunk(65536);
    while (true) {
        if (cancelFlag && cancelFlag->load()) {
            out.close();
            fs::remove(partPath, ec);
            res.error = "已取消下载";
            return res;
        }
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(req.h, &avail)) {
            out.close();
            fs::remove(partPath, ec);
            res.error = formatWinError(::GetLastError(), "读取下载流失败");
            return res;
        }
        if (avail == 0) break;

        DWORD remaining = avail;
        while (remaining > 0) {
            if (cancelFlag && cancelFlag->load()) {
                out.close();
                fs::remove(partPath, ec);
                res.error = "已取消下载";
                return res;
            }
            const DWORD want = std::min<DWORD>(remaining, static_cast<DWORD>(chunk.size()));
            DWORD got = 0;
            if (!::WinHttpReadData(req.h, chunk.data(), want, &got)) {
                out.close();
                fs::remove(partPath, ec);
                res.error = formatWinError(::GetLastError(), "读取下载数据失败");
                return res;
            }
            if (got == 0) break;
            out.write(chunk.data(), static_cast<std::streamsize>(got));
            if (!out.good()) {
                out.close();
                fs::remove(partPath, ec);
                res.error = "磁盘写入失败";
                return res;
            }
            res.bytesWritten += got;
            remaining -= got;
            if (onProgress) {
                onProgress(res.bytesWritten, totalBytes);
            }
        }
    }

    out.flush();
    out.close();
    fs::remove(finalPath, ec);
    fs::rename(partPath, finalPath, ec);
    if (ec) {
        fs::remove(partPath, ec);
        res.error = "保存下载文件失败: " + ec.message();
        return res;
    }

    if (onProgress) {
        onProgress(res.bytesWritten, totalBytes > 0 ? totalBytes : res.bytesWritten);
    }
    res.ok = true;
    return res;
}

}  // namespace win_http
