#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace win_http {

struct HttpResponse {
    int statusCode = 0;
    std::string body;
    std::string error;
};

struct DownloadResult {
    bool ok = false;
    int statusCode = 0;
    std::string error;
    std::string finalUrl;
    uint64_t bytesWritten = 0;
};

struct ProbeResult {
    bool ok = false;
    int statusCode = 0;
    int latencyMs = 99999;
};

using ProgressCallback = std::function<void(uint64_t receivedBytes, uint64_t totalBytes)>;

ProbeResult probeUrl(const std::wstring& url, int timeoutMs = 3500);

HttpResponse request(
    const std::wstring& method,
    const std::wstring& url,
    const std::string& body,
    const std::wstring& contentType,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders,
    int timeoutMs = 20000);

HttpResponse post(
    const std::wstring& url,
    const std::string& body,
    const std::wstring& contentType,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders,
    int timeoutMs = 20000);

HttpResponse get(
    const std::wstring& url,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders = {},
    int timeoutMs = 20000);

DownloadResult downloadToFile(
    const std::wstring& url,
    const std::wstring& destPath,
    const std::vector<std::pair<std::wstring, std::wstring>>& extraHeaders = {},
    ProgressCallback onProgress = {},
    const std::atomic<bool>* cancelFlag = nullptr,
    int timeoutMs = 60000);

}  // namespace win_http
