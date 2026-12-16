#include "platform/win_ocr.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <roapi.h>
#include <robuffer.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include <cstring>
#include <cwctype>

namespace win_ocr {
namespace {

class RoInitGuard {
public:
    RoInitGuard() {
        const HRESULT hr = ::RoInitialize(RO_INIT_MULTITHREADED);
        m_shouldUninit = (hr == S_OK || hr == S_FALSE);
    }
    ~RoInitGuard() {
        if (m_shouldUninit) {
            ::RoUninitialize();
        }
    }
    RoInitGuard(const RoInitGuard&) = delete;
    RoInitGuard& operator=(const RoInitGuard&) = delete;

private:
    bool m_shouldUninit = false;
};

OcrRect toOcrRect(const winrt::Windows::Foundation::Rect& r) {
    return OcrRect{r.X, r.Y, r.Width, r.Height};
}

OcrRect unionRects(const OcrRect& a, const OcrRect& b) {
    if (a.width <= 0.0f || a.height <= 0.0f) return b;
    if (b.width <= 0.0f || b.height <= 0.0f) return a;
    const float x0 = (a.x < b.x) ? a.x : b.x;
    const float y0 = (a.y < b.y) ? a.y : b.y;
    const float x1 = ((a.x + a.width) > (b.x + b.width)) ? (a.x + a.width) : (b.x + b.width);
    const float y1 = ((a.y + a.height) > (b.y + b.height)) ? (a.y + a.height) : (b.y + b.height);
    return OcrRect{x0, y0, x1 - x0, y1 - y0};
}

OcrResult runWithEngine(
    const winrt::Windows::Media::Ocr::OcrEngine& engine,
    const winrt::Windows::Graphics::Imaging::SoftwareBitmap& sbmp,
    const std::wstring& langName) {
    OcrResult res;
    res.language = langName;
    if (!engine) return res;

    const auto winrtRes = engine.RecognizeAsync(sbmp).get();
    std::wstring joined;
    const auto lines = winrtRes.Lines();
    res.lines.reserve(lines.Size());

    for (const auto& line : lines) {
        OcrLine outLine;
        outLine.text = cleanCjkSpaces(line.Text().c_str());

        OcrRect bounds{};
        const auto words = line.Words();
        outLine.words.reserve(words.Size());
        for (const auto& w : words) {
            OcrWord ow;
            ow.text = w.Text().c_str();
            ow.rect = toOcrRect(w.BoundingRect());
            bounds = unionRects(bounds, ow.rect);
            outLine.words.push_back(std::move(ow));
        }
        outLine.rect = bounds;

        if (!outLine.text.empty()) {
            if (!joined.empty()) joined.push_back(L'\n');
            joined += outLine.text;
        }
        res.lines.push_back(std::move(outLine));
    }
    res.fullText = std::move(joined);
    return res;
}

struct OcrScriptStats {
    int score = 0;
    int cjk = 0;
    int latinWordChars = 0;
};

bool isAsciiOrLatinLetter(wchar_t ch) {
    return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z') || (ch >= 0x00C0 && ch <= 0x024F);
}

OcrScriptStats analyzeOcrResult(const OcrResult& res) {
    OcrScriptStats st;
    if (res.fullText.empty()) return st;

    const std::wstring& t = res.fullText;
    const size_t n = t.size();
    for (size_t i = 0; i < n;) {
        const wchar_t ch = t[i];
        const uint32_t u = static_cast<uint32_t>(ch);
        if ((u >= 0x4E00u && u <= 0x9FFFu) || (u >= 0x3400u && u <= 0x4DBFu) || (u >= 0xF900u && u <= 0xFAFFu)) {
            ++st.cjk;
            st.score += 11;
            ++i;
        } else if ((u >= 0x3040u && u <= 0x30FFu) || (u >= 0xAC00u && u <= 0xD7AFu) || (u >= 0x0400u && u <= 0x04FFu)) {
            st.score += 10;
            ++i;
        } else if (isAsciiOrLatinLetter(ch)) {
            size_t j = i;
            while (j < n && isAsciiOrLatinLetter(t[j])) ++j;
            const int len = static_cast<int>(j - i);
            if (len >= 3) {
                st.score += len * 10;
                st.latinWordChars += len;
            } else if (len == 2) {
                st.score += 14;
                st.latinWordChars += len;
            } else {
                st.score += 1;
            }
            i = j;
        } else if (ch >= L'0' && ch <= L'9') {
            st.score += 4;
            ++i;
        } else {
            ++i;
        }
    }
    return st;
}

bool startsWithTag(const std::wstring& tag, const wchar_t* prefix) {
    if (!prefix) return false;
    const size_t plen = std::wcslen(prefix);
    if (tag.size() < plen) return false;
    for (size_t i = 0; i < plen; ++i) {
        if (std::towlower(tag[i]) != std::towlower(prefix[i])) return false;
    }
    return true;
}

}  // namespace

std::vector<OcrLangInfo> listAvailableLanguages() {
    std::vector<OcrLangInfo> list;
    list.push_back({L"auto", L"自动选择（跟随系统）"});
    try {
        RoInitGuard ro;
        const auto langs = winrt::Windows::Media::Ocr::OcrEngine::AvailableRecognizerLanguages();
        for (const auto& lang : langs) {
            OcrLangInfo info;
            info.tag = lang.LanguageTag().c_str();
            info.displayName = std::wstring(lang.DisplayName().c_str()) + L" (" + info.tag + L")";
            list.push_back(std::move(info));
        }
    } catch (...) {
        // Keep auto entry only when WinRT OCR is unavailable.
    }
    return list;
}

OcrResult recognizeRgba(const uint8_t* rgbaData, int width, int height, const std::wstring& langTag) {
    OcrResult result;
    if (!rgbaData || width <= 0 || height <= 0) {
        result.error = L"当前没有可识别的图片数据。";
        return result;
    }

    try {
        RoInitGuard ro;
        using namespace winrt::Windows::Globalization;
        using namespace winrt::Windows::Graphics::Imaging;
        using namespace winrt::Windows::Media::Ocr;
        using namespace winrt::Windows::Storage::Streams;

        const auto avail = OcrEngine::AvailableRecognizerLanguages();
        OcrEngine primaryEngine = nullptr;
        std::wstring primaryName;
        std::wstring primaryTag;
        const bool isAuto = (langTag.empty() || langTag == L"auto");

        if (!isAuto) {
            try {
                Language lang(langTag);
                if (OcrEngine::IsLanguageSupported(lang)) {
                    primaryEngine = OcrEngine::TryCreateFromLanguage(lang);
                    if (primaryEngine) {
                        primaryName = lang.DisplayName().c_str();
                        primaryTag = lang.LanguageTag().c_str();
                    }
                }
            } catch (...) {
                primaryEngine = nullptr;
            }
        }

        if (!primaryEngine) {
            primaryEngine = OcrEngine::TryCreateFromUserProfileLanguages();
            if (primaryEngine && primaryEngine.RecognizerLanguage()) {
                primaryName = primaryEngine.RecognizerLanguage().DisplayName().c_str();
                primaryTag = primaryEngine.RecognizerLanguage().LanguageTag().c_str();
            }
        }

        if (!primaryEngine && avail.Size() > 0) {
            const auto firstLang = avail.GetAt(0);
            primaryEngine = OcrEngine::TryCreateFromLanguage(firstLang);
            if (primaryEngine) {
                primaryName = firstLang.DisplayName().c_str();
                primaryTag = firstLang.LanguageTag().c_str();
            }
        }

        if (!primaryEngine) {
            result.error = L"当前 Windows 未安装可用的 OCR 语言包。请在系统「设置 → 时间和语言 → 语言」中添加中文或英语语言包。";
            return result;
        }

        const uint32_t byteCount = static_cast<uint32_t>(width) * static_cast<uint32_t>(height) * 4u;
        Buffer buf(byteCount);
        buf.Length(byteCount);

        auto byteAccess = buf.as<::Windows::Storage::Streams::IBufferByteAccess>();
        byte* dest = nullptr;
        winrt::check_hresult(byteAccess->Buffer(&dest));
        std::memcpy(dest, rgbaData, byteCount);

        SoftwareBitmap sbmp = SoftwareBitmap::CreateCopyFromBuffer(
            buf,
            BitmapPixelFormat::Rgba8,
            width,
            height,
            BitmapAlphaMode::Premultiplied);

        OcrResult best = runWithEngine(primaryEngine, sbmp, primaryName);

        if (isAuto && avail.Size() > 1) {
            OcrScriptStats bestStats = analyzeOcrResult(best);
            const bool primaryIsZh = startsWithTag(primaryTag, L"zh");
            const bool primaryIsEn = startsWithTag(primaryTag, L"en");

            const bool trySecondary =
                best.fullText.empty() ||
                (primaryIsZh && (bestStats.cjk < 4 || bestStats.latinWordChars >= bestStats.cjk)) ||
                (primaryIsEn && bestStats.score < 24) ||
                (!primaryIsZh && !primaryIsEn);

            std::wstring testedTag = primaryTag;
            if (trySecondary) {
                const wchar_t* preferredPrefix = primaryIsEn ? L"zh" : L"en";
                Language chosenSec = nullptr;
                for (const auto& lang : avail) {
                    const std::wstring tag = lang.LanguageTag().c_str();
                    if (tag == primaryTag) continue;
                    if (startsWithTag(tag, preferredPrefix)) {
                        chosenSec = lang;
                        if (tag == L"en-US" || startsWithTag(tag, L"zh-Hans")) break;
                    }
                }
                if (chosenSec) {
                    if (OcrEngine secEng = OcrEngine::TryCreateFromLanguage(chosenSec)) {
                        const std::wstring secName = chosenSec.DisplayName().c_str();
                        testedTag = chosenSec.LanguageTag().c_str();
                        OcrResult cand = runWithEngine(secEng, sbmp, secName);
                        const OcrScriptStats candStats = analyzeOcrResult(cand);
                        if (!cand.fullText.empty() &&
                            (best.fullText.empty() || candStats.score > bestStats.score * 11 / 10)) {
                            best = std::move(cand);
                            bestStats = candStats;
                        }
                    }
                }
            }

            if (best.fullText.empty()) {
                for (const auto& lang : avail) {
                    const std::wstring tag = lang.LanguageTag().c_str();
                    if (tag == primaryTag || tag == testedTag) continue;
                    if (OcrEngine extraEng = OcrEngine::TryCreateFromLanguage(lang)) {
                        OcrResult cand = runWithEngine(extraEng, sbmp, lang.DisplayName().c_str());
                        if (!cand.fullText.empty()) {
                            best = std::move(cand);
                            break;
                        }
                    }
                }
            }
        }

        sbmp.Close();
        return best;
    } catch (const winrt::hresult_error& ex) {
        result.error = std::wstring(L"Windows OCR 识别失败：") + ex.message().c_str();
        return result;
    } catch (...) {
        result.error = L"Windows OCR 识别时发生未知错误。";
        return result;
    }
}

}  // namespace win_ocr
