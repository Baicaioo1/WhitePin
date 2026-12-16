#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace win_ocr {

struct OcrRect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct OcrWord {
    std::wstring text;
    OcrRect rect;
};

struct OcrLine {
    std::wstring text;
    OcrRect rect;
    std::vector<OcrWord> words;
};

struct OcrResult {
    std::wstring fullText;
    std::vector<OcrLine> lines;
    std::wstring language;
    std::wstring error;
};

struct OcrLangInfo {
    std::wstring tag;
    std::wstring displayName;
};

std::wstring cleanCjkSpaces(const std::wstring& input);
std::vector<OcrLangInfo> listAvailableLanguages();
OcrResult recognizeRgba(const uint8_t* rgbaData, int width, int height, const std::wstring& langTag);

}  // namespace win_ocr
