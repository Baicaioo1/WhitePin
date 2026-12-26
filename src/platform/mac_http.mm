#include "platform/win_http.h"

#include <QString>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <chrono>
#include <dispatch/dispatch.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <system_error>

namespace {

struct MacDownloadState {
    std::mutex mtx;
    std::ofstream out;
    win_http::ProgressCallback onProgress;
    const std::atomic<bool>* cancelFlag = nullptr;
    bool closed = false;
    int statusCode = 0;
    uint64_t expectedBytes = 0;
    uint64_t bytesWritten = 0;
    std::string finalUrl;
    std::string error;
    dispatch_semaphore_t sema = nullptr;

    void closeStreamLocked() {
        if (!closed) {
            closed = true;
            if (out.is_open()) {
                out.flush();
                out.close();
            }
        }
    }
};

}  // namespace

@interface WhitePinDownloadDelegate : NSObject <NSURLSessionDataDelegate>
- (instancetype)initWithState:(std::shared_ptr<MacDownloadState>)state;
@end

@implementation WhitePinDownloadDelegate {
    std::shared_ptr<MacDownloadState> _state;
}

- (instancetype)initWithState:(std::shared_ptr<MacDownloadState>)state {
    self = [super init];
    if (self) {
        _state = std::move(state);
    }
    return self;
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
didReceiveResponse:(NSURLResponse*)response
 completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
    (void)session;
    (void)dataTask;
    if (!_state) {
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    std::lock_guard<std::mutex> lock(_state->mtx);
    if (_state->closed) {
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    if ([response isKindOfClass:[NSHTTPURLResponse class]]) {
        NSHTTPURLResponse* httpResp = (NSHTTPURLResponse*)response;
        _state->statusCode = static_cast<int>(httpResp.statusCode);
        if (httpResp.URL.absoluteString) {
            _state->finalUrl = QString::fromNSString(httpResp.URL.absoluteString).toStdString();
        }
        const long long cl = httpResp.expectedContentLength;
        if (cl > 0) {
            _state->expectedBytes = static_cast<uint64_t>(cl);
        }
    }
    if (_state->cancelFlag && _state->cancelFlag->load()) {
        _state->error = "已取消下载";
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    if (_state->statusCode < 200 || _state->statusCode >= 300) {
        _state->error = "HTTP 状态码 " + std::to_string(_state->statusCode);
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveData:(NSData*)data {
    (void)session;
    if (!_state) {
        [dataTask cancel];
        return;
    }
    win_http::ProgressCallback cb;
    uint64_t written = 0;
    uint64_t expected = 0;
    {
        std::lock_guard<std::mutex> lock(_state->mtx);
        if (_state->closed) {
            [dataTask cancel];
            return;
        }
        if (_state->cancelFlag && _state->cancelFlag->load()) {
            _state->error = "已取消下载";
            [dataTask cancel];
            return;
        }
        if (_state->out.is_open() && data.length > 0) {
            _state->out.write(static_cast<const char*>(data.bytes), static_cast<std::streamsize>(data.length));
            if (!_state->out.good()) {
                _state->error = "磁盘写入失败";
                [dataTask cancel];
                return;
            }
            _state->bytesWritten += static_cast<uint64_t>(data.length);
            written = _state->bytesWritten;
            expected = _state->expectedBytes;
            cb = _state->onProgress;
        }
    }
    if (cb) {
        cb(written, expected);
    }
}

- (void)URLSession:(NSURLSession*)session
              task:(NSURLSessionTask*)task
didCompleteWithError:(NSError*)error {
    (void)session;
    (void)task;
    if (!_state) return;
    dispatch_semaphore_t sema = nil;
    {
        std::lock_guard<std::mutex> lock(_state->mtx);
        if (error && _state->error.empty()) {
            if (error.code == NSURLErrorCancelled && _state->cancelFlag && _state->cancelFlag->load()) {
                _state->error = "已取消下载";
            } else {
                _state->error = QString::fromNSString(error.localizedDescription ?: @"网络下载失败").toStdString();
            }
        }
        _state->closeStreamLocked();
        sema = _state->sema;
    }
    if (sema) {
        dispatch_semaphore_signal(sema);
    }
}

@end

namespace win_http {
namespace {

NSString* toNsString(const std::wstring& ws) {
    return QString::fromStdWString(ws).toNSString();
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

    @autoreleasepool {
        NSURL* nsUrl = [NSURL URLWithString:toNsString(url)];
        if (!nsUrl) {
            resp.error = "无效的 API URL";
            return resp;
        }

        const int tm = std::clamp(timeoutMs, 2000, 120000);
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:nsUrl
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:tm / 1000.0];
        NSString* verb = method.empty() ? @"GET" : toNsString(method);
        req.HTTPMethod = verb;

        if (!contentType.empty() && ![verb isEqualToString:@"GET"]) {
            [req setValue:toNsString(contentType) forHTTPHeaderField:@"Content-Type"];
        }
        for (const auto& kv : extraHeaders) {
            if (kv.first.empty()) continue;
            [req setValue:toNsString(kv.second) forHTTPHeaderField:toNsString(kv.first)];
        }
        if (![verb isEqualToString:@"GET"] && !body.empty()) {
            req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
        }

        NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = tm / 1000.0;
        cfg.timeoutIntervalForResource = (tm + 10000) / 1000.0;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:cfg];

        __block NSData* respData = nil;
        __block NSHTTPURLResponse* httpResp = nil;
        __block NSError* netErr = nil;
        dispatch_semaphore_t sema = dispatch_semaphore_create(0);

        NSURLSessionDataTask* task = [session dataTaskWithRequest:req
                                                completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                                                    respData = data;
                                                    if ([response isKindOfClass:[NSHTTPURLResponse class]]) {
                                                        httpResp = (NSHTTPURLResponse*)response;
                                                    }
                                                    netErr = error;
                                                    dispatch_semaphore_signal(sema);
                                                }];
        [task resume];
        [session finishTasksAndInvalidate];

        const long waitRes = dispatch_semaphore_wait(
            sema, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(tm + 4000) * NSEC_PER_MSEC));
        if (waitRes != 0) {
            [task cancel];
            resp.error = "网络请求超时";
            return resp;
        }
        if (netErr) {
            resp.error = QString::fromNSString(netErr.localizedDescription ?: @"网络请求失败").toStdString();
            return resp;
        }
        if (httpResp) {
            resp.statusCode = static_cast<int>(httpResp.statusCode);
        }
        if (respData && respData.length > 0) {
            constexpr size_t kMaxResponseBytes = 4u * 1024u * 1024u;
            const size_t n = std::min<size_t>(respData.length, kMaxResponseBytes);
            resp.body.assign(static_cast<const char*>(respData.bytes), n);
        }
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

    @autoreleasepool {
        NSURL* nsUrl = [NSURL URLWithString:toNsString(url)];
        if (!nsUrl) return pr;

        const int tm = std::clamp(timeoutMs, 1000, 15000);
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:nsUrl
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:tm / 1000.0];
        req.HTTPMethod = @"GET";
        [req setValue:@"bytes=0-0" forHTTPHeaderField:@"Range"];

        NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = tm / 1000.0;
        cfg.timeoutIntervalForResource = tm / 1000.0;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:cfg];

        __block int code = 0;
        __block bool got = false;
        dispatch_semaphore_t sema = dispatch_semaphore_create(0);
        const auto t0 = std::chrono::steady_clock::now();

        NSURLSessionDataTask* task = [session dataTaskWithRequest:req
                                                completionHandler:^(NSData*, NSURLResponse* response, NSError* error) {
                                                    if (!error && [response isKindOfClass:[NSHTTPURLResponse class]]) {
                                                        code = static_cast<int>(((NSHTTPURLResponse*)response).statusCode);
                                                        got = true;
                                                    }
                                                    dispatch_semaphore_signal(sema);
                                                }];
        [task resume];
        [session finishTasksAndInvalidate];

        const long waitRes = dispatch_semaphore_wait(
            sema, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(tm + 500) * NSEC_PER_MSEC));
        const auto t1 = std::chrono::steady_clock::now();
        if (waitRes != 0) {
            [task cancel];
            return pr;
        }
        pr.statusCode = code;
        pr.latencyMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());
        pr.ok = got && (code == 200 || code == 206);
    }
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

    @autoreleasepool {
        NSURL* nsUrl = [NSURL URLWithString:toNsString(url)];
        if (!nsUrl) {
            res.error = "无效的下载地址";
            return res;
        }
        namespace fs = std::filesystem;
        const std::string utf8Dest = QString::fromStdWString(destPath).toUtf8().toStdString();
        const fs::path finalPath(utf8Dest);
        const fs::path partPath(utf8Dest + ".part");
        std::error_code ec;
        if (!finalPath.parent_path().empty()) {
            fs::create_directories(finalPath.parent_path(), ec);
        }

        auto state = std::make_shared<MacDownloadState>();
        state->out.open(partPath, std::ios::binary | std::ios::trunc);
        if (!state->out.is_open()) {
            res.error = "无法写入目标文件";
            return res;
        }
        state->onProgress = std::move(onProgress);
        state->cancelFlag = cancelFlag;
        state->sema = dispatch_semaphore_create(0);

        const int tm = std::clamp(timeoutMs, 5000, 300000);
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:nsUrl
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:tm / 1000.0];
        for (const auto& kv : extraHeaders) {
            if (kv.first.empty()) continue;
            [req setValue:toNsString(kv.second) forHTTPHeaderField:toNsString(kv.first)];
        }

        WhitePinDownloadDelegate* del = [[WhitePinDownloadDelegate alloc] initWithState:state];
        NSOperationQueue* delegateQueue = [[NSOperationQueue alloc] init];
        delegateQueue.maxConcurrentOperationCount = 1;
        NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = 30.0;
        cfg.timeoutIntervalForResource = tm / 1000.0;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:cfg delegate:del delegateQueue:delegateQueue];
        NSURLSessionDataTask* task = [session dataTaskWithRequest:req];
        [task resume];
        [session finishTasksAndInvalidate];

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(tm + 5000);
        long waitRes = -1;
        bool cancelled = false;
        while (std::chrono::steady_clock::now() < deadline) {
            if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
                cancelled = true;
                break;
            }
            waitRes = dispatch_semaphore_wait(state->sema, dispatch_time(DISPATCH_TIME_NOW, 200LL * NSEC_PER_MSEC));
            if (waitRes == 0) {
                break;
            }
        }
        if (waitRes != 0) {
            [session invalidateAndCancel];
            // Wait for any in-flight delegate callback to exit before returning to caller's stack/object lifetime.
            [delegateQueue waitUntilAllOperationsAreFinished];
            {
                std::lock_guard<std::mutex> lock(state->mtx);
                state->error = cancelled ? "已取消下载" : "下载超时";
                state->onProgress = {};
                state->closeStreamLocked();
            }
            fs::remove(partPath, ec);
            res.error = cancelled ? "已取消下载" : "下载超时";
            return res;
        }
        [delegateQueue waitUntilAllOperationsAreFinished];

        win_http::ProgressCallback finalCb;
        uint64_t expectedBytes = 0;
        {
            std::lock_guard<std::mutex> lock(state->mtx);
            state->closeStreamLocked();
            res.statusCode = state->statusCode;
            res.bytesWritten = state->bytesWritten;
            res.finalUrl = state->finalUrl;
            res.error = state->error;
            expectedBytes = state->expectedBytes;
            finalCb = state->onProgress;
            state->onProgress = {};
        }

        if (!res.error.empty()) {
            fs::remove(partPath, ec);
            return res;
        }

        fs::remove(finalPath, ec);
        fs::rename(partPath, finalPath, ec);
        if (ec) {
            fs::remove(partPath, ec);
            res.error = "保存下载文件失败: " + ec.message();
            return res;
        }

        if (finalCb) {
            finalCb(res.bytesWritten, expectedBytes > 0 ? expectedBytes : res.bytesWritten);
        }
        res.ok = true;
    }
    return res;
}

}  // namespace win_http
