#include "platform/win_http.h"

#include <QString>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <dispatch/dispatch.h>
#include <filesystem>
#include <fstream>
#include <system_error>

@interface WhitePinDownloadDelegate : NSObject <NSURLSessionDataDelegate>
@property (nonatomic, assign) const std::atomic<bool>* cancelFlag;
@property (nonatomic, assign) int statusCode;
@property (nonatomic, assign) uint64_t expectedBytes;
@property (nonatomic, assign) uint64_t bytesWritten;
@property (nonatomic, copy) NSString* finalUrlString;
@property (nonatomic, copy) NSString* errorString;
@property (nonatomic, strong) dispatch_semaphore_t sema;
- (instancetype)initWithStream:(std::ofstream*)stream
                      progress:(win_http::ProgressCallback*)progressCb
                    cancelFlag:(const std::atomic<bool>*)cancel
                     semaphore:(dispatch_semaphore_t)sema;
@end

@implementation WhitePinDownloadDelegate {
    std::ofstream* _stream;
    win_http::ProgressCallback* _progressCb;
}

- (instancetype)initWithStream:(std::ofstream*)stream
                      progress:(win_http::ProgressCallback*)progressCb
                    cancelFlag:(const std::atomic<bool>*)cancel
                     semaphore:(dispatch_semaphore_t)sema {
    self = [super init];
    if (self) {
        _stream = stream;
        _progressCb = progressCb;
        _cancelFlag = cancel;
        _sema = sema;
    }
    return self;
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
didReceiveResponse:(NSURLResponse*)response
 completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
    (void)session;
    if ([response isKindOfClass:[NSHTTPURLResponse class]]) {
        NSHTTPURLResponse* httpResp = (NSHTTPURLResponse*)response;
        self.statusCode = static_cast<int>(httpResp.statusCode);
        if (httpResp.URL.absoluteString) {
            self.finalUrlString = httpResp.URL.absoluteString;
        }
        const long long cl = httpResp.expectedContentLength;
        if (cl > 0) {
            self.expectedBytes = static_cast<uint64_t>(cl);
        }
    }
    if (self.cancelFlag && self.cancelFlag->load()) {
        self.errorString = @"已取消下载";
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    if (self.statusCode < 200 || self.statusCode >= 300) {
        self.errorString = [NSString stringWithFormat:@"HTTP 状态码 %d", self.statusCode];
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveData:(NSData*)data {
    (void)session;
    if (self.cancelFlag && self.cancelFlag->load()) {
        self.errorString = @"已取消下载";
        [dataTask cancel];
        return;
    }
    if (_stream && data.length > 0) {
        _stream->write(static_cast<const char*>(data.bytes), static_cast<std::streamsize>(data.length));
        if (!_stream->good()) {
            self.errorString = @"磁盘写入失败";
            [dataTask cancel];
            return;
        }
        self.bytesWritten += static_cast<uint64_t>(data.length);
        if (_progressCb && *_progressCb) {
            (*_progressCb)(self.bytesWritten, self.expectedBytes);
        }
    }
}

- (void)URLSession:(NSURLSession*)session
              task:(NSURLSessionTask*)task
didCompleteWithError:(NSError*)error {
    (void)session;
    (void)task;
    if (error && !self.errorString) {
        if (error.code == NSURLErrorCancelled && self.cancelFlag && self.cancelFlag->load()) {
            self.errorString = @"已取消下载";
        } else {
            self.errorString = error.localizedDescription ?: @"网络下载失败";
        }
    }
    if (self.sema) {
        dispatch_semaphore_signal(self.sema);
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

        std::ofstream out(partPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            res.error = "无法写入目标文件";
            return res;
        }

        const int tm = std::clamp(timeoutMs, 5000, 300000);
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:nsUrl
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                       timeoutInterval:tm / 1000.0];
        for (const auto& kv : extraHeaders) {
            if (kv.first.empty()) continue;
            [req setValue:toNsString(kv.second) forHTTPHeaderField:toNsString(kv.first)];
        }

        dispatch_semaphore_t sema = dispatch_semaphore_create(0);
        WhitePinDownloadDelegate* del = [[WhitePinDownloadDelegate alloc] initWithStream:&out
                                                                                progress:&onProgress
                                                                              cancelFlag:cancelFlag
                                                                               semaphore:sema];
        NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = 30.0;
        cfg.timeoutIntervalForResource = tm / 1000.0;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:cfg delegate:del delegateQueue:nil];
        NSURLSessionDataTask* task = [session dataTaskWithRequest:req];
        [task resume];
        [session finishTasksAndInvalidate];

        const long waitRes = dispatch_semaphore_wait(
            sema, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(tm + 5000) * NSEC_PER_MSEC));
        if (waitRes != 0) {
            [task cancel];
            out.close();
            fs::remove(partPath, ec);
            res.error = "下载超时";
            return res;
        }

        out.flush();
        out.close();
        res.statusCode = del.statusCode;
        res.bytesWritten = del.bytesWritten;
        if (del.finalUrlString) {
            res.finalUrl = QString::fromNSString(del.finalUrlString).toStdString();
        }
        if (del.errorString) {
            fs::remove(partPath, ec);
            res.error = QString::fromNSString(del.errorString).toStdString();
            return res;
        }

        fs::remove(finalPath, ec);
        fs::rename(partPath, finalPath, ec);
        if (ec) {
            fs::remove(partPath, ec);
            res.error = "保存下载文件失败: " + ec.message();
            return res;
        }

        if (onProgress) {
            onProgress(res.bytesWritten, del.expectedBytes > 0 ? del.expectedBytes : res.bytesWritten);
        }
        res.ok = true;
    }
    return res;
}

}  // namespace win_http
