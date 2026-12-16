#include "platform/win_ocr.h"

#include <cwctype>

namespace win_ocr {
namespace {

bool isCjkOrFullwidth(wchar_t ch) {
    const uint32_t c = static_cast<uint32_t>(ch);
    return (c >= 0x4E00u && c <= 0x9FFFu) ||
           (c >= 0x3400u && c <= 0x4DBFu) ||
           (c >= 0x3000u && c <= 0x303Fu) ||
           (c >= 0xFF00u && c <= 0xFFEFu);
}

bool isTrimSpace(wchar_t ch) {
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
}

}  // namespace

std::wstring cleanCjkSpaces(const std::wstring& input) {
    size_t start = 0;
    while (start < input.size() && isTrimSpace(input[start])) ++start;
    size_t end = input.size();
    while (end > start && isTrimSpace(input[end - 1])) --end;
    if (start >= end) return {};

    std::wstring out;
    out.reserve(end - start);

    for (size_t i = start; i < end;) {
        const wchar_t ch = input[i];
        if (!std::iswspace(ch)) {
            out.push_back(ch);
            ++i;
            continue;
        }
        size_t j = i;
        while (j < end && std::iswspace(input[j])) ++j;
        if (!out.empty() && j < end && isCjkOrFullwidth(out.back()) && isCjkOrFullwidth(input[j])) {
            // Strip extraneous spaces inserted between adjacent CJK glyphs.
        } else {
            out.push_back(L' ');
        }
        i = j;
    }
    return out;
}

}  // namespace win_ocr
