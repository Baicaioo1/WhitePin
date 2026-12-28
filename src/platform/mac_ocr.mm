#include "platform/win_ocr.h"

#include <QString>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <Vision/Vision.h>

#include <algorithm>
#include <cstring>

namespace win_ocr {
namespace {

OcrRect visionBoxToPixelRect(CGRect normBox, int imgW, int imgH) {
    const float x = std::clamp(static_cast<float>(normBox.origin.x * imgW), 0.0f, static_cast<float>(imgW));
    const float w = std::max(0.0f, static_cast<float>(normBox.size.width * imgW));
    const float topNorm = static_cast<float>(1.0 - normBox.origin.y - normBox.size.height);
    const float y = std::clamp(topNorm * imgH, 0.0f, static_cast<float>(imgH));
    const float h = std::max(0.0f, static_cast<float>(normBox.size.height * imgH));
    return OcrRect{x, y, w, h};
}

OcrRect unionRects(const OcrRect& a, const OcrRect& b) {
    if (a.width <= 0.0f || a.height <= 0.0f) return b;
    if (b.width <= 0.0f || b.height <= 0.0f) return a;
    const float x0 = std::min(a.x, b.x);
    const float y0 = std::min(a.y, b.y);
    const float x1 = std::max(a.x + a.width, b.x + b.width);
    const float y1 = std::max(a.y + a.height, b.y + b.height);
    return OcrRect{x0, y0, x1 - x0, y1 - y0};
}

QString friendlyVisionLangName(const QString& tag) {
    if (tag.startsWith(QLatin1String("zh-Hans"), Qt::CaseInsensitive)) return QStringLiteral("简体中文");
    if (tag.startsWith(QLatin1String("zh-Hant"), Qt::CaseInsensitive)) return QStringLiteral("繁體中文");
    if (tag.startsWith(QLatin1String("en"), Qt::CaseInsensitive)) return QStringLiteral("English");
    if (tag.startsWith(QLatin1String("ja"), Qt::CaseInsensitive)) return QStringLiteral("日本語");
    if (tag.startsWith(QLatin1String("ko"), Qt::CaseInsensitive)) return QStringLiteral("한국어");
    return tag;
}

}  // namespace

std::vector<OcrLangInfo> listAvailableLanguages() {
    std::vector<OcrLangInfo> list;
    list.push_back({L"auto", L"自动选择（跟随系统）"});
    @autoreleasepool {
        VNRecognizeTextRequest* req = [[VNRecognizeTextRequest alloc] init];
        req.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
        NSError* err = nil;
        NSArray<NSString*>* supported = [req supportedRecognitionLanguagesAndReturnError:&err];
        for (NSString* lang in supported) {
            const QString tag = QString::fromNSString(lang);
            const QString label = QStringLiteral("%1 (%2)").arg(friendlyVisionLangName(tag), tag);
            list.push_back({tag.toStdWString(), label.toStdWString()});
        }
    }
    return list;
}

OcrResult recognizeRgba(const uint8_t* rgbaData, int width, int height, const std::wstring& langTag) {
    OcrResult result;
    if (!rgbaData || width <= 0 || height <= 0) {
        result.error = L"输入图像为空或尺寸无效。";
        return result;
    }

    @autoreleasepool {
        const size_t byteLen = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
        CFDataRef cfData = CFDataCreate(kCFAllocatorDefault, rgbaData, static_cast<CFIndex>(byteLen));
        if (!cfData) {
            result.error = L"图像缓冲区创建失败。";
            return result;
        }
        CGDataProviderRef provider = CGDataProviderCreateWithCFData(cfData);
        CFRelease(cfData);
        if (!provider) {
            result.error = L"CGDataProvider 创建失败。";
            return result;
        }

        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGImageRef cgImg = CGImageCreate(
            static_cast<size_t>(width),
            static_cast<size_t>(height),
            8,
            32,
            static_cast<size_t>(width) * 4u,
            cs,
            kCGBitmapByteOrder32Big | kCGImageAlphaLast,
            provider,
            nullptr,
            false,
            kCGRenderingIntentDefault);
        CGColorSpaceRelease(cs);
        CGDataProviderRelease(provider);

        if (!cgImg) {
            result.error = L"创建 Vision 图像失败。";
            return result;
        }

        VNRecognizeTextRequest* req = [[VNRecognizeTextRequest alloc] init];
        req.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
        req.usesLanguageCorrection = YES;
        req.minimumTextHeight = 0.0f;

        const QString qTag = QString::fromStdWString(langTag).trimmed();
        const bool isAuto = (qTag.isEmpty() || qTag.compare(QLatin1String("auto"), Qt::CaseInsensitive) == 0);
        if (isAuto) {
            if (@available(macOS 13.0, *)) {
                req.automaticallyDetectsLanguage = YES;
            }
            req.recognitionLanguages = @[@"zh-Hans", @"zh-Hant", @"en-US", @"ja-JP", @"ko-KR"];
            result.language = L"macOS Vision (Auto)";
        } else {
            if (@available(macOS 13.0, *)) {
                req.automaticallyDetectsLanguage = NO;
            }
            req.recognitionLanguages = @[qTag.toNSString()];
            result.language = qTag.toStdWString();
        }

        VNImageRequestHandler* handler = [[VNImageRequestHandler alloc] initWithCGImage:cgImg options:@{}];
        NSError* reqErr = nil;
        const BOOL ok = [handler performRequests:@[req] error:&reqErr];
        CGImageRelease(cgImg);

        if (!ok || reqErr) {
            const QString msg = reqErr
                ? QString::fromNSString(reqErr.localizedDescription ?: @"")
                : QStringLiteral("未知错误");
            result.error = (QStringLiteral("macOS Vision OCR 识别失败：") + msg).toStdWString();
            return result;
        }

        std::wstring joined;
        for (VNRecognizedTextObservation* obs in req.results) {
            NSArray<VNRecognizedText*>* cands = [obs topCandidates:1];
            VNRecognizedText* top = cands.firstObject;
            if (!top || top.string.length == 0) continue;

            const QString lineStr = QString::fromNSString(top.string);
            const std::wstring cleanLine = cleanCjkSpaces(lineStr.toStdWString());
            if (cleanLine.empty()) continue;

            OcrLine outLine;
            outLine.text = cleanLine;
            outLine.rect = visionBoxToPixelRect(obs.boundingBox, width, height);

            // Split into whitespace-delimited tokens / words for interactive selection
            NSString* nsText = top.string;
            NSUInteger len = nsText.length;
            NSUInteger idx = 0;
            while (idx < len) {
                while (idx < len && [[NSCharacterSet whitespaceAndNewlineCharacterSet]
                                        characterIsMember:[nsText characterAtIndex:idx]]) {
                    ++idx;
                }
                if (idx >= len) break;
                NSUInteger start = idx;
                while (idx < len && ![[NSCharacterSet whitespaceAndNewlineCharacterSet]
                                         characterIsMember:[nsText characterAtIndex:idx]]) {
                    ++idx;
                }
                const NSRange tokRange = NSMakeRange(start, idx - start);
                NSString* tok = [nsText substringWithRange:tokRange];
                OcrWord w;
                w.text = QString::fromNSString(tok).toStdWString();

                NSError* boxErr = nil;
                VNRectangleObservation* wordObs = [top boundingBoxForRange:tokRange error:&boxErr];
                w.rect = wordObs ? visionBoxToPixelRect(wordObs.boundingBox, width, height) : outLine.rect;
                outLine.rect = unionRects(outLine.rect, w.rect);
                outLine.words.push_back(std::move(w));
            }

            if (outLine.words.empty()) {
                outLine.words.push_back(OcrWord{cleanLine, outLine.rect});
            }

            if (!joined.empty()) joined.push_back(L'\n');
            joined += cleanLine;
            result.lines.push_back(std::move(outLine));
        }
        result.fullText = std::move(joined);
    }
    return result;
}

}  // namespace win_ocr
