#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFont>
#include <QFrame>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QEventLoop>
#include <QFileDialog>
#include <QHoverEvent>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

#include "annotation/annotation_model.h"
#include "app/settings.h"
#include "app/single_instance.h"
#include "app/tray_manager.h"
#include "app/update_installer.h"
#include "app/updater.h"
#include "capture/capture_overlay.h"
#include "capture/capture_toolbar.h"
#include "capture/color_utils.h"
#include "ocr/ocr_worker.h"
#include "pin/card_renderer.h"
#include "pin/pin_manager.h"
#include "pin/pin_window.h"
#include "platform/win_capture.h"
#include "platform/win_hotkey.h"
#include "platform/win_ocr.h"
#include "platform/win_window_detector.h"
#ifdef Q_OS_MACOS
#include "platform/mac_coords.h"
#endif
#include "record/app_window_picker.h"
#include "record/gif_encoder.h"
#include "record/mp4_encoder.h"
#include "record/record_session.h"
#include "scroll/scroll_stitcher.h"
#include "translate/overlay_translator.h"
#include "translate/translate_popup.h"
#include "translate/translator.h"
#include "ui/glass_controls.h"
#include "ui/mac_controls.h"
#include "ui/mac_permission_dialog.h"
#include "ui/settings_dialog.h"
#include "ui/theme.h"
#include "ui/update_dialog.h"

namespace {

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "ASSERTION FAILED (%s:%d): %s\n", __FILE__, __LINE__, #cond);     \
            std::fflush(stderr);                                                                   \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (false)

double roiVariance(const QImage& img, const QRect& r) {
    double sum = 0.0;
    double sumSq = 0.0;
    int n = 0;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        for (int x = r.left(); x <= r.right(); ++x) {
            const int g = qGray(img.pixel(x, y));
            sum += g;
            sumSq += g * g;
            ++n;
        }
    }
    if (n <= 0) return 0.0;
    const double mean = sum / n;
    return (sumSq / n) - (mean * mean);
}

void testAnnotationModel() {
    AnnotationModel model;
    CHECK(model.isEmpty());
    CHECK(model.nextBadgeNumber() == 1);

    AnnotationItem rectItem;
    rectItem.type = ToolType::Rect;
    rectItem.style.color = QColor(255, 0, 0);
    rectItem.style.strokeWidth = 4;
    rectItem.rect = QRectF(20, 20, 60, 40);
    model.push(rectItem);

    AnnotationItem arrowItem;
    arrowItem.type = ToolType::Arrow;
    arrowItem.style.color = QColor(0, 255, 0);
    arrowItem.style.strokeWidth = 3;
    arrowItem.start = QPointF(100, 100);
    arrowItem.end = QPointF(180, 140);
    model.push(arrowItem);

    AnnotationItem b1;
    b1.type = ToolType::NumberBadge;
    b1.style.color = QColor(0, 122, 255);
    b1.start = QPointF(210, 40);
    b1.badgeNumber = model.nextBadgeNumber();
    CHECK(b1.badgeNumber == 1);
    model.push(b1);

    AnnotationItem b2 = b1;
    b2.start = QPointF(240, 40);
    b2.badgeNumber = model.nextBadgeNumber();
    CHECK(b2.badgeNumber == 2);
    model.push(b2);
    CHECK(model.nextBadgeNumber() == 3);

    CHECK(model.canUndo());
    CHECK(model.undo());
    CHECK(model.nextBadgeNumber() == 2);
    CHECK(model.redo());
    CHECK(model.nextBadgeNumber() == 3);

    // Hit-test verification
    CHECK(model.hitTest(QPointF(20, 40), 6.0) == 0);    // rect left edge
    CHECK(model.hitTest(QPointF(140, 120), 8.0) == 1);  // arrow midpoint
    CHECK(model.hitTest(QPointF(210, 40), 6.0) == 2);   // badge #1
    CHECK(model.hitTest(QPointF(5, 5), 4.0) == -1);     // miss

    // Undoable move
    model.recordUndoState();
    model.moveItem(0, QPointF(15, 10));
    CHECK(model.items()[0].rect == QRectF(35, 30, 60, 40));
    CHECK(model.undo());
    CHECK(model.items()[0].rect == QRectF(20, 20, 60, 40));

    // Bake verification on synthetic checkerboard
    QImage base(260, 200, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < base.height(); ++y) {
        for (int x = 0; x < base.width(); ++x) {
            const bool whiteCell = (((x / 4) + (y / 4)) % 2 == 0);
            base.setPixelColor(x, y, whiteCell ? QColor(240, 240, 240) : QColor(20, 20, 20));
        }
    }

    AnnotationModel bakeModel;
    AnnotationItem solidRect;
    solidRect.type = ToolType::Rect;
    solidRect.style.color = QColor(255, 0, 0);
    solidRect.style.strokeWidth = 4;
    solidRect.style.filled = true;
    solidRect.rect = QRectF(10, 10, 40, 40);
    bakeModel.push(solidRect);

    AnnotationItem mosaic;
    mosaic.type = ToolType::Mosaic;
    mosaic.style.mosaicBlockSize = 12;
    mosaic.rect = QRectF(70, 20, 60, 60);
    bakeModel.push(mosaic);

    AnnotationItem blur;
    blur.type = ToolType::Blur;
    blur.style.mosaicBlockSize = 8;
    blur.rect = QRectF(150, 20, 60, 60);
    bakeModel.push(blur);

    const QImage baked = bakeModel.bake(base);
    CHECK(baked.size() == base.size());

    // Exterior pixel untouched
    CHECK(baked.pixelColor(250, 190) == base.pixelColor(250, 190));

    // Solid rect border turns red
    const QColor borderPx = baked.pixelColor(10, 30);
    CHECK(borderPx.red() > 200 && borderPx.green() < 60 && borderPx.blue() < 60);

    // Mosaic block inside (70..81, 20..31) has uniform pixels
    const QColor m0 = baked.pixelColor(72, 22);
    const QColor m1 = baked.pixelColor(76, 26);
    CHECK(m0 == m1);

    // Blur reduces checkerboard variance drastically
    const double beforeVar = roiVariance(base, QRect(156, 26, 48, 48));
    const double afterVar = roiVariance(baked, QRect(156, 26, 48, 48));
    CHECK(beforeVar > 5000.0);
    CHECK(afterVar < beforeVar * 0.25);

    std::printf("[PASS] testAnnotationModel\n");
}

void testColorUtils() {
    const QColor c(47, 128, 237);
    CHECK(color_utils::formatHex(c) == QStringLiteral("#2F80ED"));
    CHECK(color_utils::formatRgb(c) == QStringLiteral("rgb(47, 128, 237)"));

    QColor out;
    CHECK(color_utils::tryParseColorText(QStringLiteral("#FFF"), &out));
    CHECK(out == QColor(255, 255, 255));

    CHECK(color_utils::tryParseColorText(QStringLiteral(" #2F80ED "), &out));
    CHECK(out == c);

    CHECK(color_utils::tryParseColorText(QStringLiteral("rgb(10, 20, 30)"), &out));
    CHECK(out == QColor(10, 20, 30));

    CHECK(color_utils::tryParseColorText(QStringLiteral("rgba(10, 20, 30, 0.5)"), &out));
    CHECK(out.red() == 10 && out.green() == 20 && out.blue() == 30 && out.alpha() == 128);

    CHECK(color_utils::tryParseColorText(QStringLiteral("10, 20, 30"), &out));
    CHECK(out == QColor(10, 20, 30));

    CHECK(!color_utils::tryParseColorText(QStringLiteral(""), &out));
    CHECK(!color_utils::tryParseColorText(QStringLiteral("hello"), &out));
    CHECK(!color_utils::tryParseColorText(QStringLiteral("#12"), &out));
    CHECK(!color_utils::tryParseColorText(QStringLiteral("rgb(300, 0, 0)"), &out));

    std::printf("[PASS] testColorUtils\n");
}

void testOcrPostProcess() {
    CHECK(win_ocr::cleanCjkSpaces(L"你 好 世 界") == L"你好世界");
    CHECK(win_ocr::cleanCjkSpaces(L"测 试 Hello World 2026") == L"测试 Hello World 2026");
    CHECK(win_ocr::cleanCjkSpaces(L"  Hello   World  ") == L"Hello World");
    CHECK(win_ocr::cleanCjkSpaces(L"中 文 ， 标 点 。") == L"中文，标点。");

    std::printf("[PASS] testOcrPostProcess\n");
}

void testCardRenderer() {
    const QImage textCard = card_renderer::renderTextCard(QStringLiteral("Hello WhitePin\n第二行测试"));
    CHECK(!textCard.isNull());
    CHECK(textCard.width() > 0 && textCard.width() <= 620 * 2);
    CHECK(textCard.height() > 0 && textCard.height() <= 740 * 2);

    const QColor target(47, 128, 237);
    const QImage colorCard = card_renderer::renderColorCard(target, QStringLiteral("#2F80ED"));
    CHECK(!colorCard.isNull());
    CHECK(colorCard.pixelColor(20, 10) == target);

    std::printf("[PASS] testCardRenderer\n");
}

void testHotkeyParser() {
    unsigned int mods = 0, vk = 0;
    CHECK(WinHotkeyManager::parseKeySequence(QStringLiteral("F1"), &mods, &vk));
    CHECK(WinHotkeyManager::parseKeySequence(QStringLiteral("F3"), &mods, &vk));
    CHECK(WinHotkeyManager::parseKeySequence(QStringLiteral("Shift+F3"), &mods, &vk));
    CHECK(WinHotkeyManager::parseKeySequence(QStringLiteral("Ctrl+Alt+T"), &mods, &vk));
    CHECK(WinHotkeyManager::parseKeySequence(QStringLiteral("PrintScreen"), &mods, &vk));

    CHECK(!WinHotkeyManager::parseKeySequence(QStringLiteral(""), &mods, &vk));
    CHECK(!WinHotkeyManager::parseKeySequence(QStringLiteral("Ctrl+"), &mods, &vk));

    std::printf("[PASS] testHotkeyParser\n");
}

void testWinOcrSmoke() {
    const auto langs = win_ocr::listAvailableLanguages();
    CHECK(!langs.empty());

    QImage img(420, 100, QImage::Format_RGBA8888);
    img.fill(Qt::white);
    {
        QPainter p(&img);
        p.setPen(Qt::black);
        QFont f(theme::uiFontFamily(), 28, QFont::Bold);
        p.setFont(f);
        p.drawText(img.rect(), Qt::AlignCenter, QStringLiteral("WhitePin OCR 2026"));
    }

    const win_ocr::OcrResult res = win_ocr::recognizeRgba(
        img.constBits(), img.width(), img.height(), L"auto");

#ifdef Q_OS_WIN
    const bool hasSystemFonts = (QGuiApplication::platformName() != QLatin1String("offscreen"));
#else
    const bool hasSystemFonts = true;
#endif
    if (langs.size() > 1 && hasSystemFonts) {
        CHECK(res.error.empty());
        const QString text = QString::fromStdWString(res.fullText);
        std::printf("  [OCR Smoke] lang=%s text=\"%s\"\n",
                    QString::fromStdWString(res.language).toUtf8().constData(),
                    text.toUtf8().constData());
        CHECK(QString(text).remove(QLatin1Char(' ')).contains(QStringLiteral("WhitePin"), Qt::CaseInsensitive));
    } else if (langs.size() > 1) {
        CHECK(res.error.empty());
        std::printf("  [OCR Smoke] Windows offscreen QPA lacks font glyph rendering; WinRT OCR verified crash-free\n");
    } else {
        CHECK(!res.error.empty());
        std::printf("  [OCR Smoke] no language pack installed, graceful error verified\n");
    }

    std::printf("[PASS] testWinOcrSmoke\n");
}

void testScrollStitcher() {
    constexpr int kW = 360;
    constexpr int kHeaderH = 40;
    constexpr int kFooterH = 32;
    constexpr int kBodyH = 1428;
    constexpr int kViewH = 300;
    constexpr int kScrollWinH = kViewH - kHeaderH - kFooterH;  // 228

    // Synthetic rich page body with unique non-repeating numbered rows
    QImage fullBody(kW, kBodyH, QImage::Format_ARGB32_Premultiplied);
    fullBody.fill(QColor(246, 248, 252));
    {
        QPainter p(&fullBody);
        QFont f(theme::monoFontFamily(), 14, QFont::Bold);
        p.setFont(f);
        for (int idx = 0; idx * 34 < kBodyH; ++idx) {
            const int y = idx * 34;
            const QColor accent((idx * 47) % 200 + 30, (idx * 91) % 180 + 40, (idx * 63) % 200 + 30);
            p.fillRect(16, y + 4, 48, 24, accent);
            p.setPen(QColor(25, 30, 42));
            p.drawText(QRect(76, y + 2, 240, 28), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("Row #%1 - Token %2").arg(idx, 3, 10, QLatin1Char('0')).arg((idx * 73) % 997));
            p.setPen(QColor(210, 216, 228));
            p.drawLine(12, y + 32, kW - 28, y + 32);
        }
    }

    auto makeViewport = [&](int offsetY) {
        QImage frame(kW, kViewH, QImage::Format_ARGB32_Premultiplied);
        QPainter p(&frame);
        // Sticky header with border & text
        p.fillRect(0, 0, kW, kHeaderH, QColor(28, 34, 48));
        p.setPen(QColor(76, 194, 255));
        p.drawText(QRect(12, 0, kW - 24, kHeaderH), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("STICKY HEADER BAR"));
        p.drawLine(0, kHeaderH - 1, kW, kHeaderH - 1);

        // Scrollable slice
        p.drawImage(0, kHeaderH, fullBody, 0, offsetY, kW, kScrollWinH);

        // Moving scrollbar thumb on far right (must be ignored by stitcher)
        p.fillRect(kW - 14, kHeaderH, 14, kScrollWinH, QColor(232, 236, 242));
        const int thumbY = kHeaderH + (offsetY * (kScrollWinH - 36)) / (kBodyH - kScrollWinH);
        p.fillRect(kW - 11, thumbY, 8, 36, QColor(120, 130, 148));

        // Sticky footer with border & text
        p.fillRect(0, kViewH - kFooterH, kW, kFooterH, QColor(36, 40, 52));
        p.setPen(QColor(220, 226, 238));
        p.drawText(QRect(12, kViewH - kFooterH, kW - 24, kFooterH), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("STICKY FOOTER BAR"));
        return frame;
    };

    ScrollStitcher stitcher;
    stitcher.reset(24000);

    const std::vector<int> offsets = {0, 140, 280, 420, 560, 700, 840, 980, 1120, 1200};
    for (size_t i = 0; i < offsets.size(); ++i) {
        const StitchOutcome out = stitcher.appendFrame(makeViewport(offsets[i]));
        CHECK(out.matched);
        if (i == 1) {
            const StitchOutcome dup = stitcher.appendFrame(makeViewport(offsets[i]));
            CHECK(dup.duplicate);
            CHECK(!dup.matched);
        }
    }

    const QImage res = stitcher.resultImage();
    CHECK(!res.isNull());
    CHECK(res.width() == kW);
    const int expectedH = kHeaderH + kBodyH + kFooterH;  // 1500
    CHECK(std::abs(res.height() - expectedH) <= 3);

    // Check sticky header & footer intact and body content matches
    CHECK(res.pixelColor(5, 10) == QColor(28, 34, 48));
    CHECK(res.pixelColor(5, res.height() - 10) == QColor(36, 40, 52));
    CHECK(res.pixelColor(30, kHeaderH + 15) == fullBody.pixelColor(30, 15));
    CHECK(res.pixelColor(30, kHeaderH + 900) == fullBody.pixelColor(30, 900));

    std::printf("[PASS] testScrollStitcher (stitched=%dx%d)\n", res.width(), res.height());
}

void testGifEncoder() {
    const QString path = QDir::temp().filePath(QStringLiteral("whitepin_test_anim.gif"));
    QFile::remove(path);

    GifEncoder gif;
    CHECK(gif.open(path, 160, 120));
    for (int i = 0; i < 5; ++i) {
        QImage frame(160, 120, QImage::Format_ARGB32_Premultiplied);
        frame.fill(QColor(24, 28, 40));
        QPainter p(&frame);
        p.fillRect(10 + i * 24, 20 + i * 10, 42, 42, QColor(50 + i * 40, 180, 240 - i * 30));
        p.setPen(Qt::white);
        p.drawText(10, 110, QStringLiteral("F%1").arg(i));
        p.end();
        CHECK(gif.writeFrame(frame, 8));
    }
    CHECK(gif.finish());

    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    f.close();
    CHECK(bytes.size() > 200);
    CHECK(bytes.startsWith("GIF89a"));
    CHECK(static_cast<uint8_t>(bytes.at(bytes.size() - 1)) == 0x3B);

    QImageReader reader(path);
    CHECK(reader.canRead());
    CHECK(reader.imageCount() == 5);
    for (int i = 0; i < 5; ++i) {
        const QImage decoded = reader.read();
        CHECK(!decoded.isNull());
        CHECK(decoded.size() == QSize(160, 120));
    }
    QFile::remove(path);

    std::printf("[PASS] testGifEncoder (%lld bytes, 5 frames decoded)\n", static_cast<long long>(bytes.size()));
}

void testMp4Encoder() {
    const QString path = QDir::temp().filePath(QStringLiteral("whitepin_test_vid.mp4"));
    QFile::remove(path);

    Mp4Encoder mp4;
    QString err;
    CHECK(mp4.open(path, 321, 241, 15, &err));
    CHECK(mp4.encodedSize() == QSize(320, 240));

    for (int i = 0; i < 10; ++i) {
        QImage frame(321, 241, QImage::Format_RGB32);
        frame.fill(QColor(20, 24, 34));
        QPainter p(&frame);
        p.fillRect(20 + i * 22, 40 + i * 8, 60, 50, QColor(76, 194, 255));
        p.end();
        CHECK(mp4.writeFrame(frame, static_cast<qint64>(i) * 66, 66));
    }
    CHECK(mp4.finish());

    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    f.close();
    CHECK(bytes.size() > 2048);
    CHECK(bytes.left(24).contains("ftyp"));
    QFile::remove(path);

    std::printf("[PASS] testMp4Encoder (%lld bytes, 320x240 H.264)\n", static_cast<long long>(bytes.size()));
}

void testTranslatorProviders() {
    // 1. OpenAI-compatible
    {
        TranslateConfig cfg;
        cfg.provider = QStringLiteral("openai_compat");
        cfg.apiUrl = QStringLiteral("https://api.openai.com/v1/chat/completions");
        cfg.apiKey = QStringLiteral("sk-test-123");
        cfg.model = QStringLiteral("gpt-4o-mini");
        cfg.targetLang = QStringLiteral("zh-CN");

        const BuiltHttpRequest req = translator_util::buildTranslateRequest(cfg, QStringLiteral("Hello"));
        CHECK(req.error.isEmpty());
        CHECK(req.headers.size() == 1);
        CHECK(req.headers[0].second == QStringLiteral("Bearer sk-test-123"));
        const QJsonDocument reqDoc = QJsonDocument::fromJson(req.body);
        CHECK(reqDoc.isObject());
        CHECK(reqDoc.object().value(QStringLiteral("model")).toString() == QStringLiteral("gpt-4o-mini"));

        const TranslateResult parsed = translator_util::parseTranslateResponse(
            cfg, 200, R"({"choices":[{"message":{"content":"你好，世界"}}]})");
        CHECK(parsed.error.isEmpty());
        CHECK(parsed.translatedText == QStringLiteral("你好，世界"));
    }

    // 2. DeepL
    {
        TranslateConfig cfg;
        cfg.provider = QStringLiteral("deepl");
        cfg.apiUrl = QStringLiteral("https://api-free.deepl.com/v2/translate");
        cfg.apiKey = QStringLiteral("dl-key-xyz");
        cfg.targetLang = QStringLiteral("zh-CN");

        const BuiltHttpRequest req = translator_util::buildTranslateRequest(cfg, QStringLiteral("Hello"));
        CHECK(req.error.isEmpty());
        CHECK(req.headers[0].second == QStringLiteral("DeepL-Auth-Key dl-key-xyz"));
        const QJsonObject obj = QJsonDocument::fromJson(req.body).object();
        CHECK(obj.value(QStringLiteral("target_lang")).toString() == QStringLiteral("ZH-HANS"));

        const TranslateResult parsed = translator_util::parseTranslateResponse(
            cfg, 200, R"({"translations":[{"text":"你好"}]})");
        CHECK(parsed.error.isEmpty());
        CHECK(parsed.translatedText == QStringLiteral("你好"));
    }

    // 3. Baidu MD5 sign + response
    {
        TranslateConfig cfg;
        cfg.provider = QStringLiteral("baidu");
        cfg.apiUrl = QStringLiteral("https://fanyi-api.baidu.com/api/trans/vip/translate");
        cfg.appId = QStringLiteral("20200101");
        cfg.apiKey = QStringLiteral("secret");
        cfg.targetLang = QStringLiteral("zh-CN");

        const BuiltHttpRequest req = translator_util::buildTranslateRequest(
            cfg, QStringLiteral("hello"), QString(), QStringLiteral("12345"));
        CHECK(req.error.isEmpty());
        const QString expectedSign = QString::fromLatin1(
            QCryptographicHash::hash("20200101hello12345secret", QCryptographicHash::Md5).toHex());
        CHECK(QString::fromUtf8(req.body).contains(QStringLiteral("sign=") + expectedSign));

        const TranslateResult parsed = translator_util::parseTranslateResponse(
            cfg, 200, R"({"trans_result":[{"src":"a","dst":"你好"},{"src":"b","dst":"世界"}]})");
        CHECK(parsed.error.isEmpty());
        CHECK(parsed.translatedText == QStringLiteral("你好\n世界"));

        const TranslateResult errParsed = translator_util::parseTranslateResponse(
            cfg, 200, R"({"error_code":"54003","error_msg":"Invalid Access Limit"})");
        CHECK(!errParsed.error.isEmpty());
    }

    // 4. Custom JSON escaping + nested array path extraction
    {
        TranslateConfig cfg;
        cfg.provider = QStringLiteral("custom_json");
        cfg.apiUrl = QStringLiteral("https://example.com/translate");
        cfg.apiKey = QStringLiteral("my-key");
        cfg.targetLang = QStringLiteral("ja");
        cfg.customAuthHeader = QStringLiteral("X-Api-Key: {{key}}");
        cfg.customBody = QStringLiteral(R"({"q": {{text_json}}, "to": "{{target}}"})");
        cfg.customResultPath = QStringLiteral("data.items[1].text");

        const QString tricky = QStringLiteral("Line \"1\"\nLine 2\\end");
        const BuiltHttpRequest req = translator_util::buildTranslateRequest(cfg, tricky);
        CHECK(req.error.isEmpty());
        CHECK(req.headers[0].first == QStringLiteral("X-Api-Key"));
        CHECK(req.headers[0].second == QStringLiteral("my-key"));
        const QJsonDocument reqDoc = QJsonDocument::fromJson(req.body);
        CHECK(reqDoc.isObject());
        CHECK(reqDoc.object().value(QStringLiteral("q")).toString() == tricky);
        CHECK(reqDoc.object().value(QStringLiteral("to")).toString() == QStringLiteral("ja"));

        const TranslateResult parsed = translator_util::parseTranslateResponse(
            cfg, 200, R"({"data":{"items":[{"text":"skip"},{"text":"テスト"}]}})");
        CHECK(parsed.error.isEmpty());
        CHECK(parsed.translatedText == QStringLiteral("テスト"));
    }

    std::printf("[PASS] testTranslatorProviders\n");
}

void testScrollStitcherSplitPane() {
    constexpr int W = 640;
    constexpr int H = 420;
    constexpr int kTop = 48;
    constexpr int kBot = 372;
    constexpr int kPaneX = 166;
    constexpr int kPaneW = 310;
    constexpr int kViewH = kBot - kTop;  // 324

    QImage scrollCanvas(kPaneW, 820, QImage::Format_ARGB32_Premultiplied);
    scrollCanvas.fill(QColor(0x12, 0x14, 0x1A));
    {
        QPainter cp(&scrollCanvas);
        for (int row = 0; row < 48; ++row) {
            const int y = 6 + row * 17;
            const QColor cardColor(
                45 + ((row * 37) % 180),
                60 + ((row * 73) % 165),
                85 + ((row * 109) % 150));
            cp.fillRect(14, y, kPaneW - 28, 13, cardColor);
            // Unique horizontal bar position per row for unambiguous vertical matching
            cp.fillRect(22 + ((row * 29) % 190), y + 3, 36, 7, QColor(0xEC, 0xF0, 0xF8));
        }
    }

    auto makeSplitFrame = [&](int scrollY) {
        QImage img(W, H, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(0x18, 0x1A, 0x21));
        QPainter p(&img);

        // Static sidebars with textured items
        for (int i = 0; i < 10; ++i) {
            const int y = kTop + 8 + i * 31;
            p.fillRect(14, y, 132, 16, QColor(34 + (i * 17) % 80, 42 + (i * 23) % 80, 58));
            p.fillRect(20, y + 4, 68, 8, QColor(0x9A, 0xA6, 0xBF));
        }
        for (int i = 0; i < 9; ++i) {
            const int y = kTop + 10 + i * 34;
            p.fillRect(494, y, 128, 18, QColor(36 + (i * 19) % 70, 40, 56 + (i * 29) % 80));
            p.fillRect(502, y + 5, 76, 8, QColor(0x88, 0x96, 0xB2));
        }

        // Scrollable center pane
        p.drawImage(kPaneX, kTop, scrollCanvas, 0, scrollY, kPaneW, kViewH);

        // Split borders
        p.fillRect(kPaneX - 1, kTop, 1, kViewH, QColor(0x2F, 0x35, 0x45));
        p.fillRect(kPaneX + kPaneW, kTop, 1, kViewH, QColor(0x2F, 0x35, 0x45));

        // Static top & bottom toolbars spanning entire width
        p.fillRect(0, 0, W, kTop, QColor(0x20, 0x24, 0x2E));
        p.fillRect(20, 14, 180, 20, QColor(0x3B, 0x43, 0x56));
        p.fillRect(0, kBot, W, H - kBot, QColor(0x1B, 0x1E, 0x26));
        p.fillRect(24, kBot + 14, 210, 18, QColor(0x2F, 0x36, 0x46));
        return img;
    };

    ScrollStitcher stitcher;
    stitcher.reset();
    assert(stitcher.cropStaticSidebars());

    const StitchOutcome o0 = stitcher.appendFrame(makeSplitFrame(0));
    assert(o0.matched && o0.deltaY == 0);
    for (int step : {120, 240, 360}) {
        const StitchOutcome o = stitcher.appendFrame(makeSplitFrame(step));
        assert(o.matched);
        assert(o.deltaY == 120);
    }

    assert(stitcher.hasStaticSidebars());
    const QRect active = stitcher.detectedActiveRect();
    assert(active.left() >= 146 && active.left() <= 185);
    assert(active.right() >= 456 && active.right() <= 495);

    const QImage cropped = stitcher.resultImage();
    assert(cropped.height() == H + 360);
    assert(cropped.width() < 400);
    assert(cropped.width() >= 270);
    const int probeXInCrop = cropped.width() / 2;
    const int probeXInCanvas = active.left() + probeXInCrop - kPaneX;
    assert(cropped.pixelColor(probeXInCrop, kTop + 520) == scrollCanvas.pixelColor(probeXInCanvas, 520));

    stitcher.setCropStaticSidebars(false);
    const QImage full = stitcher.resultImage();
    assert(full.width() == W);
    assert(full.height() == H + 360);
    assert(full.pixelColor(50, 420) == QColor(0x18, 0x1A, 0x21));
    assert(full.pixelColor(321, kTop + 520) == scrollCanvas.pixelColor(321 - kPaneX, 520));
    std::printf("[PASS] testScrollStitcherSplitPane\n");
}

void testGeminiAndGoogleFreeTranslator() {
    // 1. Free Google Translate short text (GET) and long text (POST)
    TranslateConfig gCfg;
    gCfg.provider = QStringLiteral("google_free");
    gCfg.apiUrl = QStringLiteral("https://translate.googleapis.com/translate_a/single");
    gCfg.targetLang = QStringLiteral("zh-CN");

    const BuiltHttpRequest gShort = translator_util::buildTranslateRequest(gCfg, QStringLiteral("Hello\nWorld"));
    assert(gShort.error.isEmpty());
    assert(gShort.method == QLatin1String("GET"));
    assert(gShort.url.contains(QLatin1String("client=gtx")));
    assert(gShort.url.contains(QLatin1String("tl=zh-CN")));

    const BuiltHttpRequest gLong = translator_util::buildTranslateRequest(gCfg, QString(1600, QLatin1Char('A')));
    assert(gLong.error.isEmpty());
    assert(gLong.method == QLatin1String("POST"));
    assert(gLong.body.startsWith("q="));

    const QByteArray gSample = R"([[["你好\n","Hello\n",null,null,10],["世界","World",null,null,10]],null,"en"])";
    const TranslateResult gRes = translator_util::parseTranslateResponse(gCfg, 200, gSample);
    assert(gRes.error.isEmpty());
    assert(gRes.translatedText == QStringLiteral("你好\n世界"));

    // 2. Google Gemini (Google AI Studio API)
    TranslateConfig gemCfg;
    gemCfg.provider = QStringLiteral("gemini");
    gemCfg.apiUrl = QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models/{{model}}:generateContent");
    gemCfg.model = QStringLiteral("gemini-2.5-flash");
    gemCfg.targetLang = QStringLiteral("zh-CN");

    const BuiltHttpRequest gemNoKey = translator_util::buildTranslateRequest(gemCfg, QStringLiteral("Clean screenshot"));
    assert(!gemNoKey.error.isEmpty());

    gemCfg.apiKey = QStringLiteral("AIzaTestKey123");
    const BuiltHttpRequest gemReq = translator_util::buildTranslateRequest(gemCfg, QStringLiteral("Clean screenshot"));
    assert(gemReq.error.isEmpty());
    assert(gemReq.method == QLatin1String("POST"));
    assert(gemReq.url == QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent"));
    bool foundGoogHeader = false;
    for (const auto& kv : gemReq.headers) {
        if (kv.first == QLatin1String("x-goog-api-key") && kv.second == QLatin1String("AIzaTestKey123")) {
            foundGoogHeader = true;
        }
    }
    assert(foundGoogHeader);
    const QJsonDocument gemReqDoc = QJsonDocument::fromJson(gemReq.body);
    assert(gemReqDoc.object().value(QStringLiteral("contents")).toArray().at(0).toObject()
               .value(QStringLiteral("parts")).toArray().at(0).toObject()
               .value(QStringLiteral("text")).toString() == QLatin1String("Clean screenshot"));

    const QByteArray gemResp = R"({
      "candidates": [{
        "content": {
          "parts": [
            {"thought": true, "text": "Internal reasoning"},
            {"text": "干净的截图"}
          ]
        },
        "finishReason": "STOP"
      }]
    })";
    const TranslateResult gemParsed = translator_util::parseTranslateResponse(gemCfg, 200, gemResp);
    assert(gemParsed.error.isEmpty());
    assert(gemParsed.translatedText == QStringLiteral("干净的截图"));
    std::printf("[PASS] testGeminiAndGoogleFreeTranslator\n");
}

void verifyCardRowsNoOverlap(QWidget* root, const QList<QFrame*>& cards) {
    // 1. Verify visible scroll pages do not have overlapping cards / section headers.
    for (QScrollArea* sa : root->findChildren<QScrollArea*>()) {
        if (!sa->isVisibleTo(root) || !sa->widget()) continue;
        QWidget* content = sa->widget();
        QList<QRect> topRects;
        for (QObject* child : content->children()) {
            auto* w = qobject_cast<QWidget*>(child);
            if (!w || !w->isVisibleTo(content) || w->width() <= 0 || w->height() <= 0) {
                continue;
            }
            const QRect g = w->geometry();
            assert(g.height() >= 14);
            for (const QRect& prev : topRects) {
                assert(prev.intersected(g).isEmpty());
            }
            topRects.push_back(g);
        }
    }

    // 2. Verify SettingRow / SettingConditionalRow children inside every visible MacCard.
    for (QFrame* card : cards) {
        if (!card || card->objectName() != QLatin1String("MacCard") || !card->isVisibleTo(root)) {
            continue;
        }
        QList<QRect> rects;
        for (QObject* child : card->children()) {
            auto* w = qobject_cast<QWidget*>(child);
            if (!w || !w->isVisibleTo(card)) continue;
            const QString name = w->objectName();
            if (name != QLatin1String("SettingRow") && name != QLatin1String("SettingConditionalRow")) {
                continue;
            }
            const QPoint topLeft = w->mapTo(root, QPoint(0, 0));
            const QRect g(topLeft, w->size());
            assert(g.height() >= 28);
            assert(g.width() >= 200);
            assert(card->rect().contains(w->geometry()));
            for (const QRect& prev : rects) {
                assert(prev.intersected(g).isEmpty());
            }
            rects.push_back(g);
        }
    }

    // 3. Verify widgets inside each visible SettingRow (label vs control) never overlap.
    for (QWidget* w : root->findChildren<QWidget*>()) {
        if (!w || w->objectName() != QLatin1String("SettingRow") || !w->isVisibleTo(root)) {
            continue;
        }
        QList<QRect> inner;
        for (QObject* child : w->children()) {
            auto* cw = qobject_cast<QWidget*>(child);
            if (!cw || !cw->isVisibleTo(w) || cw->width() <= 0 || cw->height() <= 0) continue;
            const QRect g = cw->geometry();
            for (const QRect& prev : inner) {
                assert(prev.intersected(g).isEmpty());
            }
            inner.push_back(g);
        }
    }
}

void testRoundedCornersAndUiSmoke() {
    // 1. Image rounded corners & opaque flattening
    QImage src(160, 100, QImage::Format_ARGB32_Premultiplied);
    src.fill(QColor(40, 120, 220));
    src.setDevicePixelRatio(2.0);

    const QImage r0 = card_renderer::applyRoundedCorners(src, 0);
    assert(r0.size() == src.size());
    assert(qAlpha(r0.pixel(0, 0)) == 255);

    const QImage r12 = card_renderer::applyRoundedCorners(src, 12);
    assert(r12.size() == src.size());
    assert(qAlpha(r12.pixel(0, 0)) == 0);
    assert(qAlpha(r12.pixel(80, 50)) == 255);

    const QImage flat = card_renderer::flattenOpaqueBackground(r12, Qt::white);
    assert(flat.pixelColor(0, 0) == QColor(Qt::white));
    assert(flat.pixelColor(80, 50) == QColor(40, 120, 220));

    // 2. SettingsDialog layout geometry check across all pages & all 16 providers
    AppSettings s = defaultAppSettings();
    s.captureCornerRadius = 14;
    SettingsDialog dlg(s);
    dlg.setAttribute(Qt::WA_DontShowOnScreen, true);
    dlg.show();
    QCoreApplication::processEvents();
    assert(dlg.currentSettings().captureCornerRadius == 14);

    auto* topBar = dlg.findChild<LiquidSegmentedBar*>(QStringLiteral("MajorCategoryBar"));
    auto* subSide = dlg.findChild<QListWidget*>(QStringLiteral("MacSubSidebar"));
    assert(topBar != nullptr && topBar->count() == 4);
    assert(subSide != nullptr);
    const QList<QFrame*> cards = dlg.findChildren<QFrame*>();
    const int expectedProviders = translator_util::providerPresets().size();
    const int expectedPrompts = translator_util::promptPresets().size();
    assert(expectedProviders == 16);

    const QString dumpDir = qEnvironmentVariable("WHITEPIN_DUMP_UI_DIR");
    auto saveUiDump = [&](const QString& filename) {
        if (dumpDir.isEmpty()) return;
        QDir().mkpath(dumpDir);
        QCoreApplication::processEvents();
        dlg.grab().save(QDir(dumpDir).filePath(filename));
    };

    for (int major = 0; major < dlg.majorCategoryCount(); ++major) {
        dlg.selectMajorCategory(major);
        QCoreApplication::processEvents();
        for (int sub = 0; sub < dlg.subCategoryCount(); ++sub) {
            dlg.selectSubCategory(sub);
            QCoreApplication::processEvents();
            verifyCardRowsNoOverlap(&dlg, dlg.findChildren<QFrame*>());
        }
    }

    // Capture primary showcase frames & exercise all 16 providers + combos on Translation sub-page (major=1, sub=0)
    dlg.selectMajorCategory(0);
    dlg.selectSubCategory(1);
    saveUiDump(QStringLiteral("settings_page_0.png"));

    dlg.selectMajorCategory(1);
    dlg.selectSubCategory(0);
    QCoreApplication::processEvents();
    {
        auto* provCombo = dlg.findChild<QComboBox*>(QStringLiteral("TransProviderCombo"));
        auto* promptCombo = dlg.findChild<QComboBox*>(QStringLiteral("TransPromptCombo"));
        assert(provCombo != nullptr && provCombo->count() == expectedProviders);
        assert(promptCombo != nullptr && promptCombo->count() == expectedPrompts);

        QWidget* provPopup = provCombo->view() ? provCombo->view()->window() : nullptr;
        CHECK(provPopup != nullptr && provPopup != &dlg);
        CHECK(provPopup->objectName() == QLatin1String("WhitePinComboPopup"));
        CHECK(provPopup->windowFlags() & Qt::FramelessWindowHint);

        for (int pi = 0; pi < provCombo->count(); ++pi) {
            provCombo->setCurrentIndex(pi);
            QCoreApplication::processEvents();
            verifyCardRowsNoOverlap(&dlg, dlg.findChildren<QFrame*>());
        }

        const int gemIdx = provCombo->findData(QStringLiteral("gemini"));
        if (gemIdx >= 0) provCombo->setCurrentIndex(gemIdx);
        dlg.selectSubCategory(1);
        for (int pr = 0; pr < promptCombo->count(); ++pr) {
            promptCombo->setCurrentIndex(pr);
            QCoreApplication::processEvents();
            verifyCardRowsNoOverlap(&dlg, dlg.findChildren<QFrame*>());
        }
        const int genPromptIdx = promptCombo->findData(QStringLiteral("general"));
        if (genPromptIdx >= 0) promptCombo->setCurrentIndex(genPromptIdx);
        QCoreApplication::processEvents();

        if (!dumpDir.isEmpty()) {
            QScrollArea* visibleScroll = nullptr;
            for (QScrollArea* sa : dlg.findChildren<QScrollArea*>()) {
                if (sa->isVisibleTo(&dlg)) visibleScroll = sa;
            }
            if (visibleScroll) visibleScroll->verticalScrollBar()->setValue(visibleScroll->verticalScrollBar()->maximum() / 2);
            saveUiDump(QStringLiteral("settings_page_1_ai_mid.png"));
            if (visibleScroll) visibleScroll->verticalScrollBar()->setValue(visibleScroll->verticalScrollBar()->maximum());
            saveUiDump(QStringLiteral("settings_page_1_ai_bot.png"));
        }

        dlg.selectSubCategory(0);
        QCoreApplication::processEvents();
        saveUiDump(QStringLiteral("settings_page_1_top.png"));

        provPopup->setAttribute(Qt::WA_DontShowOnScreen, true);
        provCombo->showPopup();
        QCoreApplication::processEvents();
        const QImage popImg = provPopup->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        CHECK(!popImg.isNull() && popImg.width() > 40 && popImg.height() > 60);
        auto checkDarkEdgePx = [](const QColor& c) {
            return c.alpha() == 255 && c.red() < 110 && c.green() < 115 && c.blue() < 130;
        };
        for (int x = 0; x < popImg.width(); x += std::max(1, popImg.width() / 16)) {
            CHECK(checkDarkEdgePx(popImg.pixelColor(x, 0)));
            CHECK(checkDarkEdgePx(popImg.pixelColor(x, popImg.height() - 1)));
        }
        for (int y = 0; y < popImg.height(); y += std::max(1, popImg.height() / 16)) {
            CHECK(checkDarkEdgePx(popImg.pixelColor(0, y)));
            CHECK(checkDarkEdgePx(popImg.pixelColor(popImg.width() - 1, y)));
        }
        const QColor insideBg = popImg.pixelColor(popImg.width() - 22, popImg.height() - 18);
        CHECK(insideBg.alpha() == 255 && insideBg.red() < 60 && insideBg.green() < 60 && insideBg.blue() < 75);

        if (!dumpDir.isEmpty()) {
            QImage comboShot = dlg.grab().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            QPainter cp(&comboShot);
            cp.drawImage(provCombo->mapTo(&dlg, QPoint(0, provCombo->height())), popImg);
            cp.end();
            comboShot.save(QDir(dumpDir).filePath(QStringLiteral("settings_combo_open.png")));
        }
        provCombo->hidePopup();

        const int custIdx = provCombo->findData(QStringLiteral("custom_json"));
        if (custIdx >= 0) provCombo->setCurrentIndex(custIdx);
        dlg.selectSubCategory(2);
        QCoreApplication::processEvents();
        saveUiDump(QStringLiteral("settings_page_1_custom.png"));
    }

    dlg.selectMajorCategory(2);
    dlg.selectSubCategory(1);
    QCoreApplication::processEvents();
    saveUiDump(QStringLiteral("settings_page_2.png"));
    (void)cards;
    dlg.close();

    // 3. CaptureToolbar corner cycling + PinWindow transparent corner handling
    CaptureToolbar tb(CaptureToolbar::Mode::Capture);
    assert(tb.cornerRadius() == 0);
    QToolButton* cornerBtn = nullptr;
    for (QToolButton* b : tb.findChildren<QToolButton*>()) {
        if (b->toolTip().contains(QStringLiteral("圆角"))) {
            cornerBtn = b;
            break;
        }
    }
    assert(cornerBtn != nullptr);
    for (int expected : {8, 12, 16, 24, 0}) {
        cornerBtn->click();
        assert(tb.cornerRadius() == expected);
    }

    if (!dumpDir.isEmpty()) {
        CaptureToolbar tbPreview(CaptureToolbar::Mode::Capture);
        tbPreview.setAttribute(Qt::WA_DontShowOnScreen, true);
        tbPreview.setActiveTool(ToolType::Brush);
        tbPreview.show();
        tbPreview.adjustSize();
        QCoreApplication::processEvents();
        tbPreview.grab().save(QDir(dumpDir).filePath(QStringLiteral("capture_toolbar_preview.png")));
        tbPreview.close();
    }

    auto* pin = new PinWindow(r12, nullptr, QStringLiteral("auto"), QStringLiteral("close"));
    assert(pin->testAttribute(Qt::WA_TranslucentBackground));
    pin->setAttribute(Qt::WA_DontShowOnScreen, true);
    pin->show();
    pin->repaint();
    QCoreApplication::processEvents();
    pin->close();
    QCoreApplication::processEvents();
    std::printf("[PASS] testRoundedCornersAndUiSmoke\n");
}

void testTranslatorPresetsAndPrompts() {
    const auto presets = translator_util::providerPresets();
    CHECK(presets.size() == 17);

    const TranslateProviderPreset* azure = translator_util::findProviderPreset(QStringLiteral("azure_translator"));
    CHECK(azure != nullptr);
    CHECK(azure->needsKey);
    CHECK(azure->needsAppId);
    CHECK(!azure->supportsModel);
    CHECK(!azure->supportsPrompt);
    CHECK(translator_util::isOpenAiStyleProvider(QStringLiteral("deepseek")));
    CHECK(translator_util::isOpenAiStyleProvider(QStringLiteral("qwen")));
    CHECK(translator_util::isOpenAiStyleProvider(QStringLiteral("siliconflow")));
    CHECK(translator_util::isLlmProvider(QStringLiteral("claude")));

    // 1. Azure AI Translator request & response
    TranslateConfig azCfg;
    azCfg.provider = QStringLiteral("azure_translator");
    azCfg.targetLang = QStringLiteral("zh-CN");
    CHECK(!translator_util::buildTranslateRequest(azCfg, QStringLiteral("Hello")).error.isEmpty());
    azCfg.apiKey = QStringLiteral("az-key-123");
    azCfg.appId = QStringLiteral("eastus");
    const BuiltHttpRequest azReq = translator_util::buildTranslateRequest(azCfg, QStringLiteral("Hello\nWorld"));
    CHECK(azReq.error.isEmpty());
    CHECK(azReq.method == QLatin1String("POST"));
    CHECK(azReq.url.contains(QLatin1String("api.cognitive.microsofttranslator.com/translate")));
    CHECK(azReq.url.contains(QLatin1String("to=zh-Hans")));
    bool hasSubKey = false;
    bool hasRegion = false;
    for (const auto& kv : azReq.headers) {
        if (kv.first == QLatin1String("Ocp-Apim-Subscription-Key") && kv.second == QLatin1String("az-key-123")) {
            hasSubKey = true;
        }
        if (kv.first == QLatin1String("Ocp-Apim-Subscription-Region") && kv.second == QLatin1String("eastus")) {
            hasRegion = true;
        }
    }
    CHECK(hasSubKey && hasRegion);
    const QJsonDocument azDoc = QJsonDocument::fromJson(azReq.body);
    CHECK(azDoc.isArray() && azDoc.array().at(0).toObject().value(QStringLiteral("Text")).toString() ==
                               QLatin1String("Hello\nWorld"));
    const TranslateResult azRes = translator_util::parseTranslateResponse(
        azCfg, 200, R"([{"translations":[{"text":"你好\n世界","to":"zh-Hans"}]}])");
    CHECK(azRes.error.isEmpty());
    CHECK(azRes.translatedText == QStringLiteral("你好\n世界"));

    // 2. Claude Messages API + system prompt + single sampling param guard (no temperature+top_p together)
    TranslateConfig claudeCfg;
    claudeCfg.provider = QStringLiteral("claude");
    claudeCfg.apiKey = QStringLiteral("sk-ant-test");
    claudeCfg.model = QStringLiteral("claude-sonnet-4-6");
    claudeCfg.targetLang = QStringLiteral("zh-CN");
    claudeCfg.temperature = 0.4;
    claudeCfg.promptPreset = QStringLiteral("academic");
    const BuiltHttpRequest claudeReq = translator_util::buildTranslateRequest(claudeCfg, QStringLiteral("Quantum circuit"));
    CHECK(claudeReq.error.isEmpty());
    bool hasAntKey = false;
    bool hasAntVer = false;
    for (const auto& kv : claudeReq.headers) {
        if (kv.first == QLatin1String("x-api-key") && kv.second == QLatin1String("sk-ant-test")) hasAntKey = true;
        if (kv.first == QLatin1String("anthropic-version") && kv.second == QLatin1String("2023-06-01")) hasAntVer = true;
    }
    CHECK(hasAntKey && hasAntVer);
    const QJsonObject claudeBody = QJsonDocument::fromJson(claudeReq.body).object();
    CHECK(claudeBody.value(QStringLiteral("system")).toString().contains(QLatin1String("academic")));
    CHECK(std::abs(claudeBody.value(QStringLiteral("temperature")).toDouble() - 0.4) < 1e-6);
    CHECK(!claudeBody.contains(QLatin1String("top_p")));

    // When non-default topP is specified, Claude uses top_p alone and omits temperature
    TranslateConfig claudeTopPCfg = claudeCfg;
    claudeTopPCfg.topP = 0.9;
    const BuiltHttpRequest claudeTopPReq = translator_util::buildTranslateRequest(claudeTopPCfg, QStringLiteral("Quantum circuit"));
    CHECK(claudeTopPReq.error.isEmpty());
    const QJsonObject claudeTopPBody = QJsonDocument::fromJson(claudeTopPReq.body).object();
    CHECK(std::abs(claudeTopPBody.value(QStringLiteral("top_p")).toDouble() - 0.9) < 1e-6);
    CHECK(!claudeTopPBody.contains(QLatin1String("temperature")));
    const TranslateResult claudeRes = translator_util::parseTranslateResponse(
        claudeCfg, 200, R"({"content":[{"type":"text","text":"量子电路"}]})");
    CHECK(claudeRes.error.isEmpty());
    CHECK(claudeRes.translatedText == QStringLiteral("量子电路"));

    // 3. DashScope qwen-mt-turbo protocol + OpenAI gpt-5-mini max_completion_tokens
    TranslateConfig qwenMtCfg;
    qwenMtCfg.provider = QStringLiteral("qwen");
    qwenMtCfg.apiKey = QStringLiteral("sk-qw-test");
    qwenMtCfg.model = QStringLiteral("qwen-mt-turbo");
    qwenMtCfg.targetLang = QStringLiteral("zh-CN");
    const BuiltHttpRequest qwenMtReq = translator_util::buildTranslateRequest(qwenMtCfg, QStringLiteral("Snap screen"));
    CHECK(qwenMtReq.error.isEmpty());
    const QJsonObject qwenMtBody = QJsonDocument::fromJson(qwenMtReq.body).object();
    const QJsonArray qwenMsgs = qwenMtBody.value(QStringLiteral("messages")).toArray();
    CHECK(qwenMsgs.size() == 1);
    CHECK(qwenMsgs.at(0).toObject().value(QStringLiteral("role")).toString() == QLatin1String("user"));
    CHECK(qwenMsgs.at(0).toObject().value(QStringLiteral("content")).toString() == QLatin1String("Snap screen"));
    const QJsonObject qwenOpts = qwenMtBody.value(QStringLiteral("translation_options")).toObject();
    CHECK(qwenOpts.value(QStringLiteral("source_lang")).toString() == QLatin1String("auto"));
    CHECK(!qwenOpts.value(QStringLiteral("target_lang")).toString().isEmpty());

    TranslateConfig gpt5Cfg;
    gpt5Cfg.provider = QStringLiteral("openai");
    gpt5Cfg.apiKey = QStringLiteral("sk-oa-test");
    gpt5Cfg.model = QStringLiteral("gpt-5-mini");
    gpt5Cfg.targetLang = QStringLiteral("zh-CN");
    gpt5Cfg.temperature = 0.2;
    gpt5Cfg.topP = 0.9;
    gpt5Cfg.maxTokens = 2048;
    const BuiltHttpRequest gpt5Req = translator_util::buildTranslateRequest(gpt5Cfg, QStringLiteral("Pin window"));
    CHECK(gpt5Req.error.isEmpty());
    const QJsonObject gpt5Body = QJsonDocument::fromJson(gpt5Req.body).object();
    CHECK(gpt5Body.value(QStringLiteral("max_completion_tokens")).toInt() == 2048);
    CHECK(!gpt5Body.contains(QLatin1String("max_tokens")));
    CHECK(!gpt5Body.contains(QLatin1String("temperature")));
    CHECK(!gpt5Body.contains(QLatin1String("top_p")));

    // 4. DeepLX + OpenAI-style preset with custom prompt template & temperature
    TranslateConfig lxCfg;
    lxCfg.provider = QStringLiteral("deeplx");
    lxCfg.targetLang = QStringLiteral("zh-CN");
    const BuiltHttpRequest lxReq = translator_util::buildTranslateRequest(lxCfg, QStringLiteral("Snapshot"));
    CHECK(lxReq.error.isEmpty());
    const QJsonObject lxBody = QJsonDocument::fromJson(lxReq.body).object();
    CHECK(lxBody.value(QStringLiteral("source_lang")).toString() == QLatin1String("AUTO"));
    const TranslateResult lxRes = translator_util::parseTranslateResponse(
        lxCfg, 200, R"({"code":200,"data":"快照"})");
    CHECK(lxRes.error.isEmpty());
    CHECK(lxRes.translatedText == QStringLiteral("快照"));

    TranslateConfig dsCfg;
    dsCfg.provider = QStringLiteral("deepseek");
    dsCfg.apiKey = QStringLiteral("sk-ds-test");
    dsCfg.targetLang = QStringLiteral("en");
    dsCfg.temperature = 0.7;
    dsCfg.promptPreset = QStringLiteral("custom");
    dsCfg.customPrompt = QStringLiteral("Strictly render into {{target_name}} ({{target}}).");
    const BuiltHttpRequest dsReq = translator_util::buildTranslateRequest(dsCfg, QStringLiteral("截图工具"));
    CHECK(dsReq.error.isEmpty());
    const QJsonObject dsBody = QJsonDocument::fromJson(dsReq.body).object();
    CHECK(std::abs(dsBody.value(QStringLiteral("temperature")).toDouble() - 0.7) < 1e-6);
    const QString sysText = dsBody.value(QStringLiteral("messages")).toArray().at(0).toObject()
                                .value(QStringLiteral("content")).toString();
    CHECK(sysText.contains(QLatin1String("English")) && sysText.contains(QLatin1String("(en)")));

    std::printf("[PASS] testTranslatorPresetsAndPrompts\n");
}

void testOverlayTranslator() {
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("12:34"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("100%"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("https://example.com/docs"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("x"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("偏好设置"), QStringLiteral("zh-CN")));
    CHECK(overlay_translator::shouldTranslateLine(QStringLiteral("Capture screen"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::isMeaningfullyTranslated(QStringLiteral("GitHub"), QStringLiteral("GitHub")));
    CHECK(overlay_translator::isMeaningfullyTranslated(QStringLiteral("Capture screen"), QStringLiteral("截取屏幕")));

    QVector<OcrQtLine> allLines(5);
    allLines[0].text = QStringLiteral("Capture screen");
    allLines[0].rect = QRectF(36, 36, 260, 44);
    allLines[1].text = QStringLiteral("92%");
    allLines[1].rect = QRectF(360, 36, 90, 44);
    allLines[2].text = QStringLiteral("Pin to desktop");
    allLines[2].rect = QRectF(36, 108, 250, 44);
    allLines[3].text = QStringLiteral("GitHub");
    allLines[3].rect = QRectF(36, 180, 140, 44);
    allLines[4].text = QStringLiteral("偏好设置");
    allLines[4].rect = QRectF(360, 180, 180, 44);

    const QVector<OcrQtLine> filtered = overlay_translator::filterTranslatableLines(allLines, QStringLiteral("zh-CN"));
    CHECK(filtered.size() == 3);
    CHECK(filtered[0].text == QStringLiteral("Capture screen"));
    CHECK(filtered[1].text == QStringLiteral("Pin to desktop"));
    CHECK(filtered[2].text == QStringLiteral("GitHub"));

    const QString packed = overlay_translator::packOcrLinesForTranslation(filtered, true);
    CHECK(packed.contains(QLatin1String("[[[0]]]")));
    CHECK(packed.contains(QLatin1String("[[[1]]]")));
    CHECK(packed.contains(QLatin1String("[[[2]]]")));

    const QStringList unpackedMarked = overlay_translator::unpackTranslatedLines(
        QStringLiteral("[[[0]]] 截取屏幕\n[[[1]]] 贴图到桌面\n[[[2]]] GitHub"), filtered.size());
    CHECK(unpackedMarked.size() == 3);
    CHECK(unpackedMarked[0] == QStringLiteral("截取屏幕"));
    CHECK(unpackedMarked[1] == QStringLiteral("贴图到桌面"));
    CHECK(unpackedMarked[2] == QStringLiteral("GitHub"));

    const QStringList unpackedPlain = overlay_translator::unpackTranslatedLines(
        QStringLiteral("Line A\nLine B"), 2);
    CHECK(unpackedPlain.size() == 2 && unpackedPlain[0] == QLatin1String("Line A") &&
          unpackedPlain[1] == QLatin1String("Line B"));

    QImage base(760, 320, QImage::Format_ARGB32_Premultiplied);
    base.fill(QColor(246, 247, 250));
    {
        QPainter p(&base);
        p.setPen(QColor(20, 20, 24));
        QFont f(theme::uiFontFamily());
        f.setPixelSize(30);
        p.setFont(f);
        for (const OcrQtLine& ln : allLines) {
            p.drawText(ln.rect, Qt::AlignLeft | Qt::AlignVCenter, ln.text);
        }
    }
    base.setDevicePixelRatio(2.0);

    auto measureInkHeight = [](const QImage& img, const QRect& box) -> int {
        int minY = box.bottom() + 1;
        int maxY = box.top() - 1;
        for (int y = box.top(); y <= box.bottom(); ++y) {
            for (int x = box.left(); x <= box.right(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.red() < 150 && c.green() < 150 && c.blue() < 150) {
                    minY = qMin(minY, y);
                    maxY = qMax(maxY, y);
                }
            }
        }
        return maxY >= minY ? (maxY - minY + 1) : 0;
    };
    auto rectsIdentical = [](const QImage& a, const QImage& b, const QRect& box) -> bool {
        for (int y = box.top(); y <= box.bottom(); ++y) {
            for (int x = box.left(); x <= box.right(); ++x) {
                if (a.pixel(x, y) != b.pixel(x, y)) return false;
            }
        }
        return true;
    };

    const QImage overlaid = overlay_translator::renderTranslatedOverlayImage(
        base, filtered, unpackedMarked, allLines);
    CHECK(overlaid.size() == base.size());
    CHECK(std::abs(overlaid.devicePixelRatio() - 2.0) < 1e-6);
    CHECK(overlaid.pixelColor(2, 2) == QColor(246, 247, 250));

    // Unrecognized/filtered/unchanged tokens stay pixel-identical to original screenshot
    CHECK(rectsIdentical(base, overlaid, QRect(356, 32, 98, 52)));   // "92%"
    CHECK(rectsIdentical(base, overlaid, QRect(32, 176, 148, 52)));  // "GitHub" unchanged
    CHECK(rectsIdentical(base, overlaid, QRect(356, 176, 188, 52))); // "偏好设置" already target

    // Translated Chinese text height closely matches original English text height at 2x HiDPI (neither tiny nor oversized)
    const int origInkH = measureInkHeight(base, QRect(32, 32, 268, 52));
    const int transInkH = measureInkHeight(overlaid, QRect(32, 32, 268, 52));
    CHECK(origInkH > 12);
    CHECK(transInkH >= static_cast<int>(origInkH * 0.78));
    CHECK(transInkH <= static_cast<int>(origInkH * 1.25));

    // Opaque patch wipeout: no trailing English glyph bleed-through to the right of shorter Chinese text
    for (int y = 44; y <= 72; ++y) {
        for (int x = 215; x <= 250; ++x) {
            CHECK(overlaid.pixelColor(x, y) == QColor(246, 247, 250));
        }
    }

    const QString dumpDir = qEnvironmentVariable("WHITEPIN_DUMP_UI_DIR");
    if (!dumpDir.isEmpty()) {
        QDir().mkpath(dumpDir);
        QImage preview(base.width() * 2 + 24, base.height(), QImage::Format_ARGB32_Premultiplied);
        preview.fill(QColor(224, 228, 236));
        QImage base1x = base;
        base1x.setDevicePixelRatio(1.0);
        QImage over1x = overlaid;
        over1x.setDevicePixelRatio(1.0);
        QPainter pv(&preview);
        pv.drawImage(0, 0, base1x);
        pv.drawImage(base.width() + 24, 0, over1x);
        pv.end();
        CHECK(preview.save(QDir(dumpDir).filePath(QStringLiteral("overlay_translate_preview.png"))));
    }

    std::printf("[PASS] testOverlayTranslator\n");
}

void testHighDpiAnnotationAndPinBrush() {
    // 1. AnnotationModel::bake() at dpr=2.0 must paint in physical image pixel coordinates without double-scaling
    QImage base(200, 120, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    base.setDevicePixelRatio(2.0);

    AnnotationModel model;
    AnnotationItem brushItem;
    brushItem.type = ToolType::Brush;
    brushItem.style.color = QColor(255, 0, 0);
    brushItem.style.strokeWidth = 6;
    brushItem.points = {QPointF(20, 30), QPointF(60, 30)};
    model.push(brushItem);

    const QImage baked = model.bake(base);
    CHECK(baked.size() == base.size());
    CHECK(std::abs(baked.devicePixelRatio() - 2.0) < 1e-6);
    CHECK(baked.pixelColor(40, 30) == QColor(255, 0, 0));
    CHECK(baked.pixelColor(40, 60) == QColor(Qt::white));
    CHECK(baked.pixelColor(80, 60) == QColor(Qt::white));

    // 2. PinWindow click on "二次标注" enters Brush mode and maps widget logical coords accurately onto 2.0x DPR image
    QImage pinImg(600, 320, QImage::Format_ARGB32_Premultiplied);
    pinImg.fill(Qt::white);
    pinImg.setDevicePixelRatio(2.0);

    auto* pin = new PinWindow(pinImg, nullptr, QStringLiteral("auto"), QStringLiteral("close"));
    pin->setAttribute(Qt::WA_DontShowOnScreen, true);
    if (pin->hoverBar()) {
        pin->hoverBar()->setAttribute(Qt::WA_DontShowOnScreen, true);
    }
    pin->show();
    QCoreApplication::processEvents();
    CHECK(pin->width() == 300 && pin->height() == 160);
    CHECK(pin->hoverBar() != nullptr && pin->hoverBar()->isWindow());

    // Hover bar must position strictly outside the pin image geometry when hovered
    QEnterEvent enterEv(QPointF(10.0, 10.0), QPointF(10.0, 10.0), pin->mapToGlobal(QPoint(10, 10)));
    QCoreApplication::sendEvent(pin, &enterEv);
    QCoreApplication::processEvents();
    CHECK(pin->hoverBar()->isVisible());
    CHECK(!pin->hoverBar()->geometry().intersects(pin->geometry()));

    QToolButton* brushToggleBtn = nullptr;
    for (QToolButton* b : pin->hoverBar()->findChildren<QToolButton*>()) {
        if (b->toolTip().contains(QStringLiteral("二次标注"))) {
            brushToggleBtn = b;
            break;
        }
    }
    CHECK(brushToggleBtn != nullptr);
    brushToggleBtn->click();
    QCoreApplication::processEvents();

    const QPointF pStart(20.0, 80.0);
    const QPointF pEnd(80.0, 80.0);
    QMouseEvent press(QEvent::MouseButtonPress, pStart, pin->mapToGlobal(pStart.toPoint()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, pEnd, pin->mapToGlobal(pEnd.toPoint()),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, pEnd, pin->mapToGlobal(pEnd.toPoint()),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(pin, &press);
    QCoreApplication::sendEvent(pin, &move);
    QCoreApplication::sendEvent(pin, &release);
    QCoreApplication::processEvents();

    const QImage drawn = pin->bakedOrientedImage();
    int hitOnTargetY = 0;
    int hitOnWrong1xY = 0;
    for (int x = 50; x <= 150; ++x) {
        for (int y = 152; y <= 168; ++y) {
            const QColor c = drawn.pixelColor(x, y);
            if (c.red() > 180 && c.green() < 120) ++hitOnTargetY;
        }
        for (int y = 74; y <= 86; ++y) {
            const QColor c = drawn.pixelColor(x, y);
            if (c.red() > 180 && c.green() < 120) ++hitOnWrong1xY;
        }
    }
    CHECK(hitOnTargetY > 20);
    CHECK(hitOnWrong1xY == 0);

    // 3. Overlay translation toggle view on PinWindow
    QImage trImg(pinImg.size(), QImage::Format_ARGB32_Premultiplied);
    trImg.fill(QColor(220, 235, 255));
    trImg.setDevicePixelRatio(2.0);
    pin->setOverlayTranslationResult(trImg, QStringLiteral("测试译文"));
    CHECK(pin->bakedOrientedImage().pixelColor(10, 10) == QColor(220, 235, 255));
    pin->toggleOverlayTranslationView();
    CHECK(pin->bakedOrientedImage().pixelColor(10, 10) == QColor(Qt::white));

    pin->close();
    QCoreApplication::processEvents();
    std::printf("[PASS] testHighDpiAnnotationAndPinBrush\n");
}

void testToolbarContentSizedStyleBar() {
    CaptureToolbar tb(CaptureToolbar::Mode::Capture);
    QWidget* mainPanel = tb.mainPanel();
    QWidget* stylePanel = tb.stylePanel();
    CHECK(mainPanel != nullptr && stylePanel != nullptr && mainPanel != stylePanel);
    CHECK(stylePanel->isHidden());

    tb.setActiveTool(ToolType::Mosaic);
    QCoreApplication::processEvents();
    CHECK(!stylePanel->isHidden());
    CHECK(stylePanel->sizeHint().width() < mainPanel->sizeHint().width());

    tb.setActiveTool(ToolType::Rect);
    QCoreApplication::processEvents();
    CHECK(!stylePanel->isHidden());
    CHECK(stylePanel->sizeHint().width() < mainPanel->sizeHint().width());

    const QString dumpDir = qEnvironmentVariable("WHITEPIN_DUMP_UI_DIR");
    if (!dumpDir.isEmpty()) {
        QDir().mkpath(dumpDir);
        // Verify vector dot size & color swatch buttons are interactive
        QVector<DotSizeButton*> dotBtns;
        QVector<ColorSwatchButton*> swatchBtns;
        for (QPushButton* pb : stylePanel->findChildren<QPushButton*>()) {
            if (auto* db = dynamic_cast<DotSizeButton*>(pb)) dotBtns.push_back(db);
            else if (auto* cb = dynamic_cast<ColorSwatchButton*>(pb)) swatchBtns.push_back(cb);
        }
        CHECK(dotBtns.size() == 3);
        dotBtns[2]->click();
        CHECK(dotBtns[2]->isSelected());
        CHECK(swatchBtns.size() >= 6);
        swatchBtns[5]->click();
        CHECK(swatchBtns[5]->isSelected());

        tb.setActiveTool(ToolType::NumberBadge);
        const int pad = 20;
        tb.setAttribute(Qt::WA_DontShowOnScreen, true);
        tb.adjustSize();
        const QSize canvasSz(tb.sizeHint().width() + pad * 2, tb.sizeHint().height() + pad * 2);
        QImage backdrop(canvasSz, QImage::Format_ARGB32_Premultiplied);
        {
            QPainter bp(&backdrop);
            QLinearGradient bg(0, 0, canvasSz.width(), canvasSz.height());
            bg.setColorAt(0.0, QColor(240, 244, 250));
            bg.setColorAt(0.45, QColor(126, 178, 232));
            bg.setColorAt(0.75, QColor(238, 178, 138));
            bg.setColorAt(1.0, QColor(58, 72, 108));
            bp.fillRect(backdrop.rect(), bg);
            bp.setRenderHint(QPainter::Antialiasing, true);
            bp.setPen(Qt::NoPen);
            bp.setBrush(QColor(255, 255, 255, 195));
            bp.drawRoundedRect(QRectF(18, 12, 220, 90), 10, 10);
            bp.setBrush(QColor(24, 144, 255, 165));
            bp.drawEllipse(QPointF(canvasSz.width() * 0.56, canvasSz.height() * 0.45), 76, 48);
            bp.setBrush(QColor(255, 118, 92, 155));
            bp.drawEllipse(QPointF(canvasSz.width() * 0.78, canvasSz.height() * 0.38), 64, 42);
            bp.setPen(QColor(30, 36, 48, 200));
            bp.setFont(QFont(theme::uiFontFamily(), 11, QFont::DemiBold));
            bp.drawText(QRect(30, 22, 196, 30), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("WhitePin Frosted Glass Demo"));
        }
        const QImage blurred = blurBackdropImage(backdrop, 4, 5);
        QWidget host;
        host.setAttribute(Qt::WA_DontShowOnScreen, true);
        host.resize(canvasSz);
        tb.setParent(&host);
        tb.setBackdropSource(&blurred, canvasSz, &host);
        tb.move(pad, pad);
        host.show();
        tb.show();
        QCoreApplication::processEvents();
        QImage preview(canvasSz, QImage::Format_ARGB32_Premultiplied);
        preview.fill(Qt::black);
        QPainter pv(&preview);
        pv.drawImage(0, 0, backdrop);
        tb.render(&pv, QPoint(pad, pad), QRegion(), QWidget::DrawChildren);
        pv.end();
        CHECK(preview.save(QDir(dumpDir).filePath(QStringLiteral("capture_toolbar_preview.png"))));
        tb.hide();
        tb.setParent(nullptr);
    }

    tb.setActiveTool(ToolType::Select);
    QCoreApplication::processEvents();
    CHECK(stylePanel->isHidden());
    CHECK(mainPanel->sizeHint().height() >= 40 && mainPanel->sizeHint().height() <= 45);
    std::printf("[PASS] testToolbarContentSizedStyleBar\n");
}

void testWindowDetectorRectStack() {
    UiaElementCache emptyUia;
    std::vector<DetectedRect> wins;
    wins.push_back({QRect(0, 0, 1920, 1080), 100, 0, false});
    wins.push_back({QRect(100, 100, 600, 400), 101, 0, true});
    wins.push_back({QRect(110, 110, 400, 36), 102, 0, true});
    wins.push_back({QRect(111, 111, 399, 35), 103, 0, true});  // Near-identical duplicate within <= 1px
    wins.push_back({QRect(120, 118, 18, 18), 104, 0, true});
    wins.push_back({QRect(126, 124, 4, 4), 105, 0, true});     // Tiny 4x4 Snipaste-level element

    const QPoint pt(127, 125);
    const std::vector<QRect> stack = hitTestRectStack(pt, wins, emptyUia);
    CHECK(stack.size() == 5);
    CHECK(stack[0] == QRect(126, 124, 4, 4));
    CHECK(stack[1] == QRect(120, 118, 18, 18));
    CHECK(stack[2].width() >= 399 && stack[2].height() >= 35);
    CHECK(stack[3] == QRect(100, 100, 600, 400));
    CHECK(stack[4] == QRect(0, 0, 1920, 1080));
    CHECK(hitTestBestRect(pt, wins, emptyUia) == QRect(126, 124, 4, 4));
    std::printf("[PASS] testWindowDetectorRectStack\n");
}

void testTranslatorAdvancedParams() {
    // 1. Gemini 3.8 Flash: Base URL completion, thinkingLevel, topP, maxTokens, systemPrompt, userPrompt, deep-merged extraBody, extraHeaders
    TranslateConfig gemCfg;
    gemCfg.provider = QStringLiteral("gemini");
    gemCfg.apiUrl = QStringLiteral("https://generativelanguage.googleapis.com/v1beta");
    gemCfg.apiKey = QStringLiteral("AIzaGem3Test");
    gemCfg.model = QStringLiteral("gemini-3.8-flash");
    gemCfg.targetLang = QStringLiteral("en");
    gemCfg.temperature = 0.0;
    gemCfg.topP = 0.85;
    gemCfg.maxTokens = 2048;
    gemCfg.thinkingLevel = QStringLiteral("low");
    gemCfg.systemPrompt = QStringLiteral("You are a native {{to}} translator.");
    gemCfg.userPrompt = QStringLiteral("Translate to {{to}}:\n\n{{text}}");
    gemCfg.extraBody = QStringLiteral(R"({
      "generationConfig": {
        "maxOutputTokens": 4096,
        "thinkingConfig": {
          "thinkingLevel": "medium"
        }
      }
    })");
    gemCfg.extraHeaders = QStringLiteral("X-Custom-Trace: trace-001");

    const BuiltHttpRequest gemReq = translator_util::buildTranslateRequest(gemCfg, QStringLiteral("你好"));
    CHECK(gemReq.error.isEmpty());
    CHECK(gemReq.url == QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models/gemini-3.8-flash:generateContent"));
    bool hasCustomHdr = false;
    for (const auto& kv : gemReq.headers) {
        if (kv.first == QLatin1String("X-Custom-Trace") && kv.second == QLatin1String("trace-001")) {
            hasCustomHdr = true;
        }
    }
    CHECK(hasCustomHdr);
    const QJsonObject gemObj = QJsonDocument::fromJson(gemReq.body).object();
    const QString sysText = gemObj.value(QStringLiteral("system_instruction")).toObject()
                                .value(QStringLiteral("parts")).toArray().at(0).toObject()
                                .value(QStringLiteral("text")).toString();
    CHECK(sysText == QLatin1String("You are a native English translator."));
    const QString usrText = gemObj.value(QStringLiteral("contents")).toArray().at(0).toObject()
                                .value(QStringLiteral("parts")).toArray().at(0).toObject()
                                .value(QStringLiteral("text")).toString();
    CHECK(usrText == QStringLiteral("Translate to English:\n\n你好"));
    const QJsonObject genCfg = gemObj.value(QStringLiteral("generationConfig")).toObject();
    CHECK(std::abs(genCfg.value(QStringLiteral("temperature")).toDouble() - 0.0) < 1e-6);
    CHECK(std::abs(genCfg.value(QStringLiteral("topP")).toDouble() - 0.85) < 1e-6);
    CHECK(genCfg.value(QStringLiteral("maxOutputTokens")).toInt() == 4096);
    CHECK(genCfg.value(QStringLiteral("thinkingConfig")).toObject().value(QStringLiteral("thinkingLevel")).toString() ==
          QLatin1String("medium"));

    // 2. Invalid extraBody JSON produces clear error
    gemCfg.extraBody = QStringLiteral("{invalid-json");
    const BuiltHttpRequest badBody = translator_util::buildTranslateRequest(gemCfg, QStringLiteral("你好"));
    CHECK(!badBody.error.isEmpty());

    // 3. OpenRouter Base URL auto-completion + reasoning_effort
    TranslateConfig orCfg;
    orCfg.provider = QStringLiteral("openrouter");
    orCfg.apiUrl = QStringLiteral("https://openrouter.ai/api/v1");
    orCfg.apiKey = QStringLiteral("sk-or-test");
    orCfg.thinkingLevel = QStringLiteral("medium");
    orCfg.maxTokens = 1024;
    const BuiltHttpRequest orReq = translator_util::buildTranslateRequest(orCfg, QStringLiteral("Hello"));
    CHECK(orReq.error.isEmpty());
    CHECK(orReq.url == QStringLiteral("https://openrouter.ai/api/v1/chat/completions"));
    const QJsonObject orBody = QJsonDocument::fromJson(orReq.body).object();
    CHECK(orBody.value(QStringLiteral("reasoning_effort")).toString() == QLatin1String("medium"));
    CHECK(orBody.value(QStringLiteral("max_tokens")).toInt() == 1024);

    // 4. Claude Base URL auto-completion + thinking budget & max_tokens > budget_tokens guard
    TranslateConfig clCfg;
    clCfg.provider = QStringLiteral("claude");
    clCfg.apiUrl = QStringLiteral("https://api.anthropic.com");
    clCfg.apiKey = QStringLiteral("sk-ant-test");
    clCfg.thinkingLevel = QStringLiteral("high");
    clCfg.temperature = 0.3;
    clCfg.topP = 0.9;
    clCfg.maxTokens = 2048;
    const BuiltHttpRequest clReq = translator_util::buildTranslateRequest(clCfg, QStringLiteral("Hello"));
    CHECK(clReq.error.isEmpty());
    CHECK(clReq.url == QStringLiteral("https://api.anthropic.com/v1/messages"));
    const QJsonObject clBody = QJsonDocument::fromJson(clReq.body).object();
    const int clBudget = clBody.value(QStringLiteral("thinking")).toObject().value(QStringLiteral("budget_tokens")).toInt();
    CHECK(clBudget == 8192);
    CHECK(clBody.value(QStringLiteral("max_tokens")).toInt() >= clBudget + 2048);
    CHECK(!clBody.contains(QStringLiteral("temperature")));
    CHECK(!clBody.contains(QStringLiteral("top_p")));

    std::printf("[PASS] testTranslatorAdvancedParams\n");
}

void testInSelectionTranslateAndExternalPinHoverBar() {
    MonitorSnapshot snap;
    snap.image = QImage(600, 400, QImage::Format_ARGB32_Premultiplied);
    snap.image.fill(QColor(245, 246, 250));
    snap.physicalRect = QRect(0, 0, 600, 400);
    snap.logicalRect = QRect(0, 0, 600, 400);
    snap.dpr = 1.0;

    std::vector<DetectedRect> wins;
    UiaElementCache uiaCache;
    TranslateConfig tCfg;
    tCfg.provider = QStringLiteral("google_free");
    tCfg.targetLang = QStringLiteral("zh-CN");

    CaptureOverlay ov(
        snap, &wins, &uiaCache, nullptr, QStringLiteral("auto"),
        CaptureOverlay::Intent::Normal, 0, QStringLiteral("overlay"), nullptr, tCfg);
    ov.setAttribute(Qt::WA_DontShowOnScreen, true);
    ov.show();
    QCoreApplication::processEvents();

    // Drag selection (40, 40) -> (340, 220)
    const QPointF p1(40.0, 40.0);
    const QPointF p2(340.0, 220.0);
    QMouseEvent mPress(QEvent::MouseButtonPress, p1, ov.mapToGlobal(p1.toPoint()),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mMove(QEvent::MouseMove, p2, ov.mapToGlobal(p2.toPoint()),
                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mRel(QEvent::MouseButtonRelease, p2, ov.mapToGlobal(p2.toPoint()),
                     Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&ov, &mPress);
    QCoreApplication::sendEvent(&ov, &mMove);
    QCoreApplication::sendEvent(&ov, &mRel);
    QCoreApplication::processEvents();
    CHECK(ov.hasSelection());

    // Pressing T keeps CaptureOverlay open and positions SelectionTranslateBar outside the selection
    QKeyEvent pressT(QEvent::KeyPress, Qt::Key_T, Qt::NoModifier);
    QCoreApplication::sendEvent(&ov, &pressT);
    QCoreApplication::processEvents();
    CHECK(ov.isVisible());
    CHECK(ov.isSelectionTranslateActive());
    CHECK(ov.translateBar() != nullptr && ov.translateBar()->isVisible());
    const QRect selRect(40, 40, 300, 180);
    CHECK(!ov.translateBar()->geometry().intersects(selRect));

    // Pressing Esc exits translation mode back to selection toolbar without closing overlay
    QKeyEvent pressEsc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&ov, &pressEsc);
    QCoreApplication::processEvents();
    CHECK(!ov.isSelectionTranslateActive());
    CHECK(ov.isVisible());
    CHECK(ov.toolbar() != nullptr && ov.toolbar()->isVisible());

    ov.close();
    QCoreApplication::processEvents();

    // Regression: CaptureOverlay stays coordinate-invariant if OS clamps/shifts window by menu bar (e.g. macOS 38pt)
    {
        MonitorSnapshot shiftedSnap;
        shiftedSnap.image = QImage(1200, 800, QImage::Format_ARGB32_Premultiplied);
        shiftedSnap.image.fill(QColor(240, 242, 246));
        {
            QPainter mp(&shiftedSnap.image);
            mp.fillRect(100, 200, 80, 80, QColor(255, 0, 128));
        }
        shiftedSnap.image.setDevicePixelRatio(2.0);
        shiftedSnap.logicalRect = QRect(0, 0, 600, 400);
        shiftedSnap.physicalRect = QRect(0, 0, 1200, 800);
        shiftedSnap.dpr = 2.0;

        CaptureOverlay shiftedOv(shiftedSnap, &wins, &uiaCache, nullptr, QStringLiteral("auto"));
        shiftedOv.setAttribute(Qt::WA_DontShowOnScreen, true);
        shiftedOv.show();
        shiftedOv.move(0, 38);
        QCoreApplication::processEvents();
        CHECK(shiftedOv.monitorOriginOffset() == QPoint(0, 38));

        const QPointF sp1(50.0, 62.0);   // monitor logical (50, 100) -> phys (100, 200)
        const QPointF sp2(250.0, 162.0); // monitor logical (250, 200) -> phys (500, 400)
        QMouseEvent sPress(QEvent::MouseButtonPress, sp1, shiftedOv.mapToGlobal(sp1.toPoint()),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent sMove(QEvent::MouseMove, sp2, shiftedOv.mapToGlobal(sp2.toPoint()),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent sRel(QEvent::MouseButtonRelease, sp2, shiftedOv.mapToGlobal(sp2.toPoint()),
                         Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&shiftedOv, &sPress);
        QCoreApplication::sendEvent(&shiftedOv, &sMove);
        QCoreApplication::sendEvent(&shiftedOv, &sRel);
        QCoreApplication::processEvents();

        const QImage cropped = shiftedOv.bakeSelection(false);
        CHECK(cropped.size() == QSize(401, 201)); // QRect(topLeft, bottomRight) is inclusive
        CHECK(cropped.pixelColor(20, 20) == QColor(255, 0, 128));
        shiftedOv.close();
        QCoreApplication::processEvents();
    }

    // Regression: PinWindow click deadzone + LeftButton guard + PinManager explicit (0,0)
    {
        QImage pinImg(160, 120, QImage::Format_ARGB32_Premultiplied);
        pinImg.fill(QColor(80, 140, 240));
        PinManager mgr(nullptr);
        PinWindow* pin = mgr.pinImage(pinImg, QPoint(0, 0), 1.0, QString(), true);
        CHECK(pin != nullptr);
        CHECK(pin->pos() == QPoint(0, 0));
        pin->setAttribute(Qt::WA_DontShowOnScreen, true);
        pin->move(200, 150);
        QCoreApplication::processEvents();
        const QPoint basePos = pin->pos();

        // Construct and dispatch each event sequentially so Qt 6 does not overwrite shared QEventPoint coords.
        auto sendMouse = [&](QEvent::Type type, const QPointF& localPt, const QPointF& globalPt,
                             Qt::MouseButton btn, Qt::MouseButtons btns) {
            QMouseEvent ev(type, localPt, localPt, globalPt, btn, btns, Qt::NoModifier);
            QCoreApplication::sendEvent(pin, &ev);
        };

        // 1) Micro-jitter click (<3px) must not shift pin
        const QPointF c0(50.0, 50.0);
        const QPointF cJit(51.5, 51.0);
        sendMouse(QEvent::MouseButtonPress, c0, basePos + c0, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, cJit, basePos + cJit, Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, cJit, basePos + cJit, Qt::LeftButton, Qt::NoButton);
        CHECK(pin->pos() == basePos);

        // 2) Stray move with no LeftButton held after press must cancel drag instead of sticking
        sendMouse(QEvent::MouseButtonPress, c0, basePos + c0, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, QPointF(90.0, 90.0), basePos + QPointF(90.0, 90.0),
                  Qt::NoButton, Qt::NoButton);
        CHECK(pin->pos() == basePos);

        // 3) Intentional drag (>=3px) moves pin cleanly by exact delta
        const QPointF dEnd(70.0, 65.0);
        sendMouse(QEvent::MouseButtonPress, c0, basePos + c0, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, dEnd, basePos + dEnd, Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, dEnd, basePos + dEnd, Qt::LeftButton, Qt::NoButton);
        QCoreApplication::processEvents();
        CHECK(pin->pos() == basePos + QPoint(20, 15));

        mgr.closeAll();
        QCoreApplication::processEvents();
    }

    std::printf("[PASS] testInSelectionTranslateAndExternalPinHoverBar\n");
}

void testNumberBadgeAndVisualPreview() {
    AnnotationModel model;
    auto pushBadge = [&](const QPointF& pt, int num, const QColor& col) {
        AnnotationItem item;
        item.type = ToolType::NumberBadge;
        item.style.color = col;
        item.style.strokeWidth = 4;
        item.start = pt;
        item.badgeNumber = num;
        model.push(item);
    };
    pushBadge(QPointF(68, 60), 1, QColor(255, 59, 48));
    pushBadge(QPointF(128, 130), 10, QColor(48, 209, 88));
    pushBadge(QPointF(255, 60), 2, QColor(10, 132, 255));
    pushBadge(QPointF(315, 130), 25, QColor(255, 214, 10));

    const QRectF rSingle = boundingRectOf(model.items()[0]);
    const QRectF rDouble = boundingRectOf(model.items()[1]);
    CHECK(std::abs(rSingle.width() - rSingle.height()) < 1e-3);
    CHECK(rDouble.width() > rDouble.height());
    CHECK(model.hitTest(QPointF(rDouble.left() + 3.0, rDouble.center().y()), 2.0) == 1);

    QImage canvas(400, 190, QImage::Format_ARGB32_Premultiplied);
    {
        QPainter bg(&canvas);
        bg.fillRect(0, 0, 200, 190, QColor(242, 244, 248));
        bg.fillRect(200, 0, 200, 190, QColor(22, 24, 32));
    }
    const QImage baked = model.bake(canvas);
    CHECK(baked.size() == canvas.size());
    CHECK(baked.pixelColor(68, 60) != QColor(242, 244, 248));

    const QString dumpDir = qEnvironmentVariable("WHITEPIN_DUMP_UI_DIR");
    if (!dumpDir.isEmpty()) {
        QDir().mkpath(dumpDir);
        CHECK(baked.save(QDir(dumpDir).filePath(QStringLiteral("number_badge_preview.png"))));
    }
    std::printf("[PASS] testNumberBadgeAndVisualPreview\n");
}

void testOcrSmallDarkAndMultilingual() {
    CHECK(overlay_translator::shouldTranslateLine(QStringLiteral("口 Settings"), QStringLiteral("zh-CN")));
    CHECK(overlay_translator::shouldTranslateLine(QStringLiteral("Download 下载"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("偏好设置"), QStringLiteral("zh-CN")));
    CHECK(overlay_translator::shouldTranslateLine(QStringLiteral("偏好设置"), QStringLiteral("en")));

    QVector<OcrQtLine> zhLines(1);
    zhLines[0].text = QStringLiteral("屏幕截图偏好设置");
    zhLines[0].rect = QRectF(10, 10, 180, 28);
    CHECK(overlay_translator::suggestFallbackTargetLang(zhLines, QStringLiteral("zh-CN")) == QLatin1String("en"));

    QVector<OcrQtLine> numLines(1);
    numLines[0].text = QStringLiteral("2026-12-03");
    numLines[0].rect = QRectF(10, 10, 120, 24);
    CHECK(overlay_translator::suggestFallbackTargetLang(numLines, QStringLiteral("zh-CN")).isEmpty());

    const auto langs = win_ocr::listAvailableLanguages();
#ifdef Q_OS_WIN
    const bool hasSystemFonts = (QGuiApplication::platformName() != QLatin1String("offscreen"));
#else
    const bool hasSystemFonts = true;
#endif
    if (langs.size() > 1 && hasSystemFonts) {
        OcrService ocr;
        auto runSync = [&](const QImage& img) -> OcrQtResult {
            OcrQtResult captured;
            QEventLoop loop;
            const quint64 wantId = ocr.recognizeAsync(img, QStringLiteral("auto"));
            const QMetaObject::Connection conn = QObject::connect(
                &ocr, &OcrService::ocrFinished, &loop,
                [&](quint64 id, const OcrQtResult& res) {
                    if (id == wantId) {
                        captured = res;
                        loop.quit();
                    }
                });
            QTimer::singleShot(8000, &loop, &QEventLoop::quit);
            loop.exec();
            QObject::disconnect(conn);
            return captured;
        };

        // 1. Small tight light crop (tests adaptive upscaling + edge padding)
        QImage smallLight(156, 30, QImage::Format_ARGB32_Premultiplied);
        smallLight.fill(QColor(246, 247, 250));
        {
            QPainter p(&smallLight);
            p.setPen(QColor(24, 26, 32));
            QFont f(theme::uiFontFamily());
            f.setPixelSize(14);
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
            p.drawText(smallLight.rect(), Qt::AlignCenter, QStringLiteral("Save Capture"));
        }
        const OcrQtResult smallRes = runSync(smallLight);
        CHECK(smallRes.error.isEmpty());
        CHECK(smallRes.fullText.contains(QStringLiteral("Save"), Qt::CaseInsensitive) ||
              smallRes.fullText.contains(QStringLiteral("Capture"), Qt::CaseInsensitive));

        // 2. Dark-mode crop (tests dark-background auto inversion + English/multi-lang scoring)
        QImage darkImg(280, 48, QImage::Format_ARGB32_Premultiplied);
        darkImg.fill(QColor(30, 32, 40));
        {
            QPainter p(&darkImg);
            p.setPen(QColor(235, 240, 248));
            QFont f(theme::uiFontFamily());
            f.setPixelSize(16);
            p.setFont(f);
            p.drawText(darkImg.rect(), Qt::AlignCenter, QStringLiteral("Capture Tool"));
        }
        const OcrQtResult darkRes = runSync(darkImg);
        CHECK(darkRes.error.isEmpty());
        CHECK(darkRes.fullText.contains(QStringLiteral("Capture"), Qt::CaseInsensitive) ||
              darkRes.fullText.contains(QStringLiteral("Tool"), Qt::CaseInsensitive));
    }

    std::printf("[PASS] testOcrSmallDarkAndMultilingual\n");
}

void testTranslatePopupAndSaveDirDialog() {
    TranslatePopup popup(nullptr);
    CHECK(popup.width() >= 580 && popup.height() >= 480);
    CHECK(popup.minimumWidth() >= 420 && popup.minimumHeight() >= 340);
    const QList<QPlainTextEdit*> edits = popup.findChildren<QPlainTextEdit*>();
    CHECK(edits.size() == 2);
    CHECK(edits[0]->maximumHeight() > 1000);
    auto* combo = popup.findChild<QComboBox*>();
    CHECK(combo != nullptr && combo->view() != nullptr);
    CHECK(combo->view()->window()->objectName() == QLatin1String("WhitePinComboPopup"));
    CHECK(combo->view()->window()->windowFlags() & Qt::FramelessWindowHint);

    const QString dumpDir = qEnvironmentVariable("WHITEPIN_DUMP_UI_DIR");
    if (!dumpDir.isEmpty()) {
        QDir().mkpath(dumpDir);
        popup.setAttribute(Qt::WA_DontShowOnScreen, true);
        edits[0]->setPlainText(QStringLiteral("Clean screenshots & split-pane scroll capture for Windows and macOS."));
        edits[1]->setPlainText(QStringLiteral("面向 Windows 与 macOS 的轻量原生截图、分栏滚动长截图与原位翻译工具。"));
        popup.resize(440, 320);
        popup.show();
        QCoreApplication::processEvents();
        const QPixmap popPix = popup.grab();
        const qreal dpr = popPix.devicePixelRatio();
        QImage bg(
            qRound(popup.width() * dpr),
            qRound(popup.height() * dpr),
            QImage::Format_ARGB32_Premultiplied);
        bg.setDevicePixelRatio(dpr);
        bg.fill(QColor(16, 18, 24));
        QPainter pv(&bg);
        pv.drawPixmap(0, 0, popPix);
        pv.end();
        CHECK(bg.save(QDir(dumpDir).filePath(QStringLiteral("translate_popup_preview.png"))));
        popup.hide();
    }

    QFileDialog* dirDlg = SettingsDialog::createSaveDirDialog(nullptr, QDir::tempPath());
    CHECK(dirDlg != nullptr);
    CHECK(dirDlg->fileMode() == QFileDialog::Directory);
    CHECK(!dirDlg->testOption(QFileDialog::ShowDirsOnly));
    const QString filtersJoined = dirDlg->nameFilters().join(QLatin1Char('|'));
    CHECK(filtersJoined.contains(QStringLiteral("*.mp4")) && filtersJoined.contains(QStringLiteral("*.gif")));
    delete dirDlg;

    std::printf("[PASS] testTranslatePopupAndSaveDirDialog\n");
}

void testUpdaterAndDialog() {
    // 1. Semantic version comparison
    CHECK(!updater_util::currentVersion().isEmpty());
    CHECK(updater_util::isNewerVersion(QStringLiteral("1.1.0"), QStringLiteral("1.0.0")));
    CHECK(updater_util::isNewerVersion(QStringLiteral("v1.2.0"), QStringLiteral("1.1.0")));
    CHECK(updater_util::isNewerVersion(QStringLiteral("1.10.0"), QStringLiteral("1.2.0")));
    CHECK(!updater_util::isNewerVersion(QStringLiteral("v1.1.0"), QStringLiteral("1.1.0")));
    CHECK(!updater_util::isNewerVersion(QStringLiteral("1.0.9"), QStringLiteral("1.1.0")));
    CHECK(updater_util::isNewerVersion(QStringLiteral("2.0.0-beta.1"), QStringLiteral("1.9.9")));

    // 2. Clean release-notes extraction (marker & raw markdown fallback)
    const QString markedBody = QStringLiteral(
        "Header noise\n"
        "<!-- WHITEPIN_CHANGELOG_START -->\n"
        "### 本次更新内容\n"
        "- **图标重绘**：匹配 WhiteSee 风格\n"
        "- 支持 macOS 原生录屏与 OCR\n"
        "<!-- WHITEPIN_CHANGELOG_END -->\n\n"
        "### 下载地址\n| 平台 | 文件 |\n| --- | --- |\n| Windows | WhitePin.zip |\n");
    const QString extractedMarked = updater_util::extractCleanReleaseNotes(markedBody);
    CHECK(extractedMarked.contains(QStringLiteral("图标重绘：匹配 WhiteSee 风格")));
    CHECK(!extractedMarked.contains(QStringLiteral("WHITEPIN_CHANGELOG")));
    CHECK(!extractedMarked.contains(QStringLiteral("| Windows |")));

    const QString rawFallbackBody = QStringLiteral(
        "## WhitePin v1.2.0\n"
        "<p>修复若干问题。</p>\n"
        "• 新增自定义快捷方式\n\n"
        "## Downloads\n"
        "| OS | Asset |\n"
        "| --- | --- |\n"
        "| macOS | WhitePin.dmg |\n");
    const QString extractedFallback = updater_util::extractCleanReleaseNotes(rawFallbackBody);
    CHECK(extractedFallback.contains(QStringLiteral("修复若干问题。")));
    CHECK(extractedFallback.contains(QStringLiteral("新增自定义快捷方式")));
    CHECK(!extractedFallback.contains(QStringLiteral("<p>")));
    CHECK(!extractedFallback.contains(QStringLiteral("| macOS |")));

    // 3. GitHub Releases JSON parser
    const QByteArray sampleJson = R"({
        "tag_name": "v1.2.0",
        "html_url": "https://github.com/Baicaioo1/WhitePin/releases/tag/v1.2.0",
        "body": "<!-- WHITEPIN_CHANGELOG_START -->\n• 修复问题并优化性能\n<!-- WHITEPIN_CHANGELOG_END -->",
        "assets": [
            {"name": "WhitePin-v1.2.0-win64-portable.zip", "browser_download_url": "https://example.com/WhitePin.zip"},
            {"name": "WhitePin-v1.2.0-win64-Setup.exe", "browser_download_url": "https://example.com/WhitePin-Setup.exe"},
            {"name": "WhitePin-v1.2.0-macos.dmg", "browser_download_url": "https://example.com/WhitePin.dmg"},
            {"name": "WhitePin-v1.2.0-macos.pkg", "browser_download_url": "https://example.com/WhitePin.pkg"}
        ]
    })";
    const UpdateInfo parsed = updater_util::parseGitHubReleaseJson(sampleJson, QStringLiteral("1.1.1"), false);
    CHECK(parsed.error.isEmpty());
    CHECK(parsed.latestVersion == QStringLiteral("1.2.0"));
    CHECK(parsed.hasUpdate);
    CHECK(parsed.releaseNotes.contains(QStringLiteral("修复问题并优化性能")));
#ifdef Q_OS_MACOS
    CHECK(parsed.assetName == QStringLiteral("WhitePin-v1.2.0-macos.pkg"));
#else
    CHECK(parsed.assetName == QStringLiteral("WhitePin-v1.2.0-win64-portable.zip"));
    const UpdateInfo parsedSetup = updater_util::parseGitHubReleaseJson(sampleJson, QStringLiteral("1.1.1"), true);
    CHECK(parsedSetup.assetName == QStringLiteral("WhitePin-v1.2.0-win64-Setup.exe"));
#endif

    // 3b. Web fallback note extraction & deterministic asset URL filling
    UpdateInfo fallbackInfo;
    fallbackInfo.latestVersion = QStringLiteral("1.2.0");
    updater_util::fillFallbackAssetForVersion(fallbackInfo, false);
    CHECK(fallbackInfo.downloadUrl.contains(QStringLiteral("v1.2.0/")));
#ifdef Q_OS_MACOS
    CHECK(fallbackInfo.assetName == QStringLiteral("WhitePin-v1.2.0-macos.pkg"));
#else
    CHECK(fallbackInfo.assetName == QStringLiteral("WhitePin-v1.2.0-win64-portable.zip"));
    UpdateInfo fallbackSetup;
    fallbackSetup.latestVersion = QStringLiteral("1.2.0");
    updater_util::fillFallbackAssetForVersion(fallbackSetup, true);
    CHECK(fallbackSetup.assetName == QStringLiteral("WhitePin-v1.2.0-win64-Setup.exe"));
#endif

    const QString sampleWebHtml = QStringLiteral(
        "<div class=\"markdown-body my-3\">"
        "<ul><li><strong>热更新</strong>：自动替换旧版并重启</li><li>修复配置丢失</li></ul>"
        "<h3>Download based on your OS</h3><table><tr><td>skip</td></tr></table></div>");
    const QString webNotes = updater_util::extractReleaseNotesFromWebHtml(sampleWebHtml, QStringLiteral("1.2.0"));
    CHECK(webNotes.contains(QStringLiteral("热更新：自动替换旧版并重启")));
    CHECK(webNotes.contains(QStringLiteral("修复配置丢失")));
    CHECK(!webNotes.contains(QStringLiteral("skip")));

    // 3c. Hot-update installer mode description, extracted root discovery, ZIP & script generation
    CHECK(update_installer::describeAutoUpdateMode(QStringLiteral("WhitePin-v1.2.0-win64-Setup.exe")).contains(QStringLiteral("静默安装")));
    CHECK(update_installer::describeAutoUpdateMode(QStringLiteral("WhitePin-v1.2.0-win64-portable.zip")).contains(QStringLiteral("便携版")));
    CHECK(update_installer::describeAutoUpdateMode(QStringLiteral("WhitePin-v1.2.0-macos.pkg")).contains(QStringLiteral("macOS")));
    CHECK(update_installer::describeAutoUpdateMode(QStringLiteral("WhitePin-v1.2.0-macos.dmg")).contains(QStringLiteral("DMG")));

    {
        QTemporaryDir rootProbeDir;
        CHECK(rootProbeDir.isValid());
        const QString flatDir = rootProbeDir.filePath(QStringLiteral("flat"));
        QDir().mkpath(flatDir);
        QFile f1(QDir(flatDir).filePath(QStringLiteral("WhitePin.exe")));
        CHECK(f1.open(QIODevice::WriteOnly));
        f1.write("MZ");
        f1.close();
        CHECK(update_installer::findExtractedRoot(flatDir, QStringLiteral("WhitePin.exe")) == QDir::cleanPath(flatDir));

        const QString nestedBase = rootProbeDir.filePath(QStringLiteral("nested"));
        const QString nestedInner = QDir(nestedBase).filePath(QStringLiteral("WhitePin"));
        QDir().mkpath(nestedInner);
        QFile f2(QDir(nestedInner).filePath(QStringLiteral("WhitePin.exe")));
        CHECK(f2.open(QIODevice::WriteOnly));
        f2.write("MZ");
        f2.close();
        CHECK(update_installer::findExtractedRoot(nestedBase, QStringLiteral("WhitePin.exe")) == QDir::cleanPath(nestedInner));
        CHECK(update_installer::findExtractedRoot(nestedBase, QStringLiteral("Missing.exe")).isEmpty());
    }

#ifdef Q_OS_WIN
    {
        QTemporaryDir zipWorkDir;
        CHECK(zipWorkDir.isValid());
        const QString payloadDir = zipWorkDir.filePath(QStringLiteral("src/WhitePin"));
        QDir().mkpath(payloadDir);
        QFile fakeExe(QDir(payloadDir).filePath(QStringLiteral("WhitePin.exe")));
        CHECK(fakeExe.open(QIODevice::WriteOnly));
        QByteArray peBytes(80000, '\0');
        peBytes[0] = 'M';
        peBytes[1] = 'Z';
        fakeExe.write(peBytes);
        fakeExe.close();

        QFile fakeDll(QDir(payloadDir).filePath(QStringLiteral("Qt6Core.dll")));
        CHECK(fakeDll.open(QIODevice::WriteOnly));
        fakeDll.write("stub");
        fakeDll.close();

        const QString zipPath = zipWorkDir.filePath(QStringLiteral("test_update.zip"));
        QString srcSq = QDir::toNativeSeparators(payloadDir);
        srcSq.replace(QLatin1Char('\''), QStringLiteral("''"));
        QString zipSq = QDir::toNativeSeparators(zipPath);
        zipSq.replace(QLatin1Char('\''), QStringLiteral("''"));
        QProcess mkZip;
        mkZip.start(
            QStringLiteral("powershell.exe"),
            {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
             QStringLiteral("-Command"),
             QStringLiteral("Compress-Archive -Path '%1' -DestinationPath '%2' -Force").arg(srcSq, zipSq)});
        CHECK(mkZip.waitForFinished(30000) && mkZip.exitCode() == 0);

        const QString outExtract = zipWorkDir.filePath(QStringLiteral("extracted"));
        QString extractErr;
        CHECK(update_installer::extractPortableZip(zipPath, outExtract, &extractErr));
        CHECK(extractErr.isEmpty());
        const QString foundRoot = update_installer::findExtractedRoot(outExtract, QStringLiteral("WhitePin.exe"));
        CHECK(!foundRoot.isEmpty());
        CHECK(QFileInfo::exists(QDir(foundRoot).filePath(QStringLiteral("Qt6Core.dll"))));

        const QString badZip = zipWorkDir.filePath(QStringLiteral("corrupt.zip"));
        QFile bf(badZip);
        CHECK(bf.open(QIODevice::WriteOnly));
        bf.write("not a zip");
        bf.close();
        QString badErr;
        CHECK(!update_installer::extractPortableZip(badZip, zipWorkDir.filePath(QStringLiteral("bad_out")), &badErr));
        CHECK(!badErr.isEmpty());

        const QString trickyDir = QStringLiteral("D:\\O'Brien\\桌面 应用\\WhitePin\\");
        const QString setupScript = update_installer::buildWindowsSetupScript(
            4242,
            trickyDir + QStringLiteral("Setup.exe"),
            trickyDir + QStringLiteral("WhitePin.exe"),
            QStringLiteral("C:\\Temp\\WhitePinUpdate\\"),
            trickyDir + QStringLiteral("Downloads\\Setup.exe"));
        CHECK(setupScript.contains(QStringLiteral("Wait-Process -Id 4242")));
        CHECK(setupScript.contains(QStringLiteral("Stop-Process -Id 4242 -Force")));
        CHECK(setupScript.contains(QStringLiteral("O''Brien")));
        CHECK(setupScript.contains(QStringLiteral("'/VERYSILENT'")));
        CHECK(setupScript.contains(QStringLiteral("'/CLOSEAPPLICATIONS'")));
        CHECK(!setupScript.contains(QStringLiteral("\\'")));

        const QString portScript = update_installer::buildWindowsPortableScript(
            5353,
            QStringLiteral("C:\\Temp\\extracted\\WhitePin\\"),
            trickyDir,
            trickyDir + QStringLiteral("WhitePin.exe"),
            QStringLiteral("C:\\Temp\\WhitePinUpdate\\"),
            trickyDir + QStringLiteral("Downloads\\pack.zip"));
        CHECK(portScript.contains(QStringLiteral("Wait-Process -Id 5353")));
        CHECK(portScript.contains(QStringLiteral("Stop-Process -Id 5353 -Force")));
        CHECK(portScript.contains(QStringLiteral("robocopy 'C:\\Temp\\extracted\\WhitePin' 'D:\\O''Brien\\桌面 应用\\WhitePin'")));
        CHECK(portScript.contains(QStringLiteral("/XF 'whitepin.ini' 'snappin.ini'")));
        CHECK(!portScript.contains(QStringLiteral("\\'")));
    }
#endif

    // 4. UpdateDialog states + SettingsDialog Page 4 bidirectional toggle sync
    UpdateDialog updDlg(true, false);
    updDlg.setAttribute(Qt::WA_DontShowOnScreen, true);
    updDlg.setWhatsNewState(updater_util::currentVersion(), updater_util::currentReleaseNotes());
    CHECK(updDlg.mode() == UpdateDialog::Mode::WhatsNew);
    CHECK(updDlg.notesText().contains(updater_util::currentVersion()));
    CHECK(updDlg.notesText().size() > 40);
    CHECK(updDlg.autoCheckChecked());
    CHECK(!updDlg.suppressPromptsChecked());

    int autoSignals = 0;
    int muteSignals = 0;
    QString ignoredVer;
    QObject::connect(&updDlg, &UpdateDialog::autoCheckChanged, &updDlg, [&](bool) { ++autoSignals; });
    QObject::connect(&updDlg, &UpdateDialog::suppressPromptsChanged, &updDlg, [&](bool) { ++muteSignals; });
    QObject::connect(&updDlg, &UpdateDialog::ignoreVersionRequested, &updDlg, [&](const QString& v) { ignoredVer = v; });

    updDlg.syncUpdatePreferences(false, true);
    CHECK(autoSignals == 0 && muteSignals == 0);  // QSignalBlocker prevents loop
    CHECK(!updDlg.autoCheckChecked());
    CHECK(updDlg.suppressPromptsChecked());

    updDlg.syncUpdatePreferences(true, false);
    updDlg.setCheckResult(parsed);
    CHECK(updDlg.mode() == UpdateDialog::Mode::UpdateAvailable);
    CHECK(updDlg.titleText().contains(QStringLiteral("1.2.0")));
#ifdef Q_OS_MACOS
    CHECK(updDlg.subtitleText().contains(QStringLiteral("系统安装器")));
    CHECK(updDlg.primaryButtonText() == QStringLiteral("下载安装包 (.pkg)"));
#else
    CHECK(updDlg.subtitleText().contains(QStringLiteral("应用内")));
    CHECK(updDlg.primaryButtonText() == QStringLiteral("立即更新并重启"));
#endif

    updDlg.setDownloadProgress(512 * 1024, 1024 * 1024);
    CHECK(updDlg.mode() == UpdateDialog::Mode::Downloading);
    updDlg.setInstallingState(QStringLiteral("正在自动替换并重启 WhitePin…"));
    CHECK(updDlg.mode() == UpdateDialog::Mode::Installing);
    CHECK(updDlg.subtitleText().contains(QStringLiteral("自动替换")));
    updDlg.reject();  // Installing state must block accidental Esc/close
    CHECK(updDlg.mode() == UpdateDialog::Mode::Installing);
    updDlg.show();
    QCoreApplication::processEvents();
    CHECK(!updDlg.close());  // User close button still blocked during install
    updDlg.prepareForAppExit();
    QCoreApplication::processEvents();
    CHECK(!updDlg.isVisible());

    // SingleInstanceGuard prevents duplicate concurrent instances and releases cleanly
    const QString testLockName = QStringLiteral("WhitePin_UnitTest_Lock_%1")
                                     .arg(QCoreApplication::applicationPid());
    {
        SingleInstanceGuard g1(testLockName, 0);
        CHECK(g1.isPrimary());
        SingleInstanceGuard g2(testLockName, 0);
        CHECK(!g2.isPrimary());
    }
    {
        SingleInstanceGuard g3(testLockName, 0);
        CHECK(g3.isPrimary());
    }

    updDlg.setManualInstallReady(QStringLiteral("C:/Downloads/WhitePin-v1.2.0-win64-Setup.exe"), QStringLiteral("目录只读"));
    CHECK(updDlg.mode() == UpdateDialog::Mode::ReadyToInstall);
    CHECK(updDlg.subtitleText() == QStringLiteral("目录只读"));
    CHECK(updDlg.primaryButtonText() == QStringLiteral("运行安装向导"));

    updDlg.setManualInstallReady(QStringLiteral("C:/Downloads/WhitePin-v1.2.0-win64-portable.zip"), QStringLiteral("权限不足"));
    CHECK(updDlg.primaryButtonText() == QStringLiteral("打开安装包目录"));

    updDlg.setDownloadFailed(QStringLiteral("网络超时"));
    CHECK(updDlg.mode() == UpdateDialog::Mode::Failed);
    updDlg.restoreUpdateAvailable();
    CHECK(updDlg.mode() == UpdateDialog::Mode::UpdateAvailable);
    const QList<MacSwitch*> updSwitches = updDlg.findChildren<MacSwitch*>();
    CHECK(updSwitches.size() == 2);
    updSwitches[1]->setChecked(true);
    CHECK(muteSignals == 1);
    updSwitches[1]->setChecked(false);

    AppSettings st = defaultAppSettings();
    st.autoCheckUpdates = true;
    st.suppressUpdatePrompts = false;
    st.ignoredUpdateVersion = QStringLiteral("1.1.9");
    st.lastSeenVersion = QStringLiteral("1.1.0");
    SettingsDialog sd(st);
    sd.setAttribute(Qt::WA_DontShowOnScreen, true);
    sd.show();
    sd.selectMajorCategory(3);
    sd.selectSubCategory(1);
    QCoreApplication::processEvents();
    const AppSettings outSt = sd.currentSettings();
    CHECK(outSt.autoCheckUpdates);
    CHECK(!outSt.suppressUpdatePrompts);
    CHECK(outSt.ignoredUpdateVersion == QStringLiteral("1.1.9"));
    CHECK(outSt.lastSeenVersion == QStringLiteral("1.1.0"));

    // Verify no overlap on Settings Page 4 & MacPermissionDialog smoke
    verifyCardRowsNoOverlap(&sd, sd.findChildren<QFrame*>());
    MacPermissionDialog permDlg;
    permDlg.setAttribute(Qt::WA_DontShowOnScreen, true);
    permDlg.refreshStatus();

    const QString dumpDir = qEnvironmentVariable("WHITEPIN_DUMP_UI_DIR");
    if (!dumpDir.isEmpty()) {
        QDir().mkpath(dumpDir);
        UpdateInfo previewInfo = parsed;
        previewInfo.currentVersion = QStringLiteral("1.3.3");
        previewInfo.latestVersion = QStringLiteral("1.3.4");
        previewInfo.assetName = QStringLiteral("WhitePin-v1.3.4-win64-Setup.exe");
        previewInfo.releaseNotes = updater_util::currentReleaseNotes();
        updDlg.setCheckResult(previewInfo);
        updDlg.show();
        QCoreApplication::processEvents();
        CHECK(updDlg.grab().save(QDir(dumpDir).filePath(QStringLiteral("update_dialog_preview.png"))));
        updDlg.hide();

        QCoreApplication::processEvents();
        CHECK(sd.grab().save(QDir(dumpDir).filePath(QStringLiteral("settings_page_3.png"))));
    }
    sd.hide();

    std::printf("[PASS] testUpdaterAndDialog\n");
}

void testExternalSmartReselect() {
    MonitorSnapshot snap;
    snap.logicalRect = QRect(0, 0, 800, 600);
    snap.physicalRect = QRect(0, 0, 800, 600);
    snap.dpr = 1.0;
    snap.image = QImage(800, 600, QImage::Format_ARGB32_Premultiplied);
    snap.image.fill(QColor(30, 34, 46));

    std::vector<DetectedRect> wins;
    wins.push_back({QRect(40, 40, 220, 180), 101, 0, false, QStringLiteral("LeftApp")});
    wins.push_back({QRect(380, 120, 300, 240), 102, 1, false, QStringLiteral("RightApp")});

    UiaElementCache cache;
    CaptureOverlay ov(snap, &wins, &cache, nullptr, QStringLiteral("auto"));
    ov.setAttribute(Qt::WA_DontShowOnScreen, true);
    ov.show();
    QCoreApplication::processEvents();

    auto sendMouse = [&](QEvent::Type t, const QPointF& pt, Qt::MouseButton btn, Qt::MouseButtons btns) {
        QMouseEvent ev(t, pt, pt, pt, btn, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(&ov, &ev);
    };

    // Select LeftApp by clicking inside it
    sendMouse(QEvent::MouseMove, QPointF(120, 120), Qt::NoButton, Qt::NoButton);
    sendMouse(QEvent::MouseButtonPress, QPointF(120, 120), Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, QPointF(120, 120), Qt::LeftButton, Qt::NoButton);
    CHECK(ov.hasSelection());
    CHECK(ov.selectionPhysicalRect() == QRect(40, 40, 220, 180));

    // Move cursor outside selection onto RightApp: smart hover must activate dynamically
    sendMouse(QEvent::MouseMove, QPointF(500, 220), Qt::NoButton, Qt::NoButton);
    CHECK(ov.isExternalHoverActive());
    CHECK(ov.externalHoverPhysicalRect() == QRect(380, 120, 300, 240));

    // Click outside switches selection immediately to RightApp
    sendMouse(QEvent::MouseButtonPress, QPointF(500, 220), Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, QPointF(500, 220), Qt::LeftButton, Qt::NoButton);
    CHECK(ov.selectionPhysicalRect() == QRect(380, 120, 300, 240));

    // Drag outside draws custom new selection rect instead of snapping to LeftApp
    sendMouse(QEvent::MouseMove, QPointF(60, 60), Qt::NoButton, Qt::NoButton);
    CHECK(ov.isExternalHoverActive());
    sendMouse(QEvent::MouseButtonPress, QPointF(60, 60), Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, QPointF(190, 150), Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, QPointF(190, 150), Qt::LeftButton, Qt::NoButton);
    CHECK(ov.selectionPhysicalRect() == QRect(QPoint(60, 60), QPoint(190, 150)).normalized());

    // HoverMove fallback activates external smart hover outside selection (macOS Cocoa path)
    QHoverEvent hEv(QEvent::HoverMove, QPointF(500, 220), QPointF(500, 220), QPointF(190, 150));
    QCoreApplication::sendEvent(&ov, &hEv);
    CHECK(ov.isExternalHoverActive());
    CHECK(ov.externalHoverPhysicalRect() == QRect(380, 120, 300, 240));

    // Entering toolbar clears external smart hover highlight
    if (CaptureToolbar* tb = ov.toolbar()) {
        QEnterEvent enterEv(QPointF(8, 8), QPointF(8, 8), QPointF(8, 8));
        QCoreApplication::sendEvent(tb, &enterEv);
        CHECK(!ov.isExternalHoverActive());

        // Clicking on toolbar panel area (e.g., padding/gap) must NOT clear selection or start re-select
        const QRect beforeSel = ov.selectionPhysicalRect();
        const QPoint barPt = tb->mapToParent(QPoint(4, 4));
        sendMouse(QEvent::MouseButtonPress, QPointF(barPt), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(barPt), Qt::LeftButton, Qt::NoButton);
        CHECK(ov.selectionPhysicalRect() == beforeSel);
        CHECK(tb->isVisible());

        // With an annotation tool active, clicking outside selection must NOT wipe selection or reset toolbar tool
        tb->setActiveTool(ToolType::Rect);
        emit tb->toolChanged(ToolType::Rect);
        QCoreApplication::processEvents();
        sendMouse(QEvent::MouseButtonPress, QPointF(500, 220), Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, QPointF(500, 220), Qt::LeftButton, Qt::NoButton);
        CHECK(ov.selectionPhysicalRect() == beforeSel);
        CHECK(tb->activeTool() == ToolType::Rect);

        tb->setActiveTool(ToolType::Select);
        emit tb->toolChanged(ToolType::Select);
        QCoreApplication::processEvents();
    }

    // Hovering directly over the enlarged toolbar panel must NOT activate external smart hover
    QHoverEvent hBarEv(QEvent::HoverMove, QPointF(480, 185), QPointF(480, 185), QPointF(500, 220));
    QCoreApplication::sendEvent(&ov, &hBarEv);
    CHECK(!ov.isExternalHoverActive());

    // Moving back outside (below enlarged toolbar, inside RightApp) via HoverMove re-activates external smart hover
    QHoverEvent hEv2(QEvent::HoverMove, QPointF(480, 240), QPointF(480, 240), QPointF(480, 185));
    QCoreApplication::sendEvent(&ov, &hEv2);
    CHECK(ov.isExternalHoverActive());
    ov.syncOriginOffset();
    QCoreApplication::sendEvent(&ov, &hEv2);
    sendMouse(QEvent::MouseMove, QPointF(480, 240), Qt::NoButton, Qt::NoButton);
    CHECK(ov.isExternalHoverActive());

    // Edge-case blurBackdropImage safety (1x1, 16x16, 800x600)
    for (const QSize sz : {QSize(1, 1), QSize(16, 16), QSize(800, 600)}) {
        QImage src(sz, QImage::Format_ARGB32_Premultiplied);
        src.fill(QColor(120, 180, 240));
        const QImage out = blurBackdropImage(src, 4, 5);
        CHECK(!out.isNull());
        CHECK(out.width() >= 1 && out.height() >= 1);
    }

    ov.close();
    std::printf("[PASS] testExternalSmartReselect\n");
}

void testTwoLevelSettingsAndLiquidControls() {
    AppSettings s = defaultAppSettings();
    s.autostartElevated = true;
    s.recordMode = QStringLiteral("window");
    s.recordFormat = QStringLiteral("mov");
    s.recordFps = 60;
    s.updateMirrorMode = QStringLiteral("mirror");

    SettingsDialog dlg(s);
    dlg.setAttribute(Qt::WA_DontShowOnScreen, true);
    dlg.show();
    CHECK(dlg.majorCategoryCount() == 4);
    dlg.selectMajorCategory(0);
    CHECK(dlg.subCategoryCount() == 3);
    dlg.selectMajorCategory(1);
    CHECK(dlg.subCategoryCount() == 3);
    dlg.selectMajorCategory(2);
    CHECK(dlg.subCategoryCount() == 3);
    dlg.selectMajorCategory(3);
    CHECK(dlg.subCategoryCount() == 2);

    const AppSettings out = dlg.currentSettings();
    CHECK(out.autostartElevated);
    CHECK(out.recordMode == QStringLiteral("window"));
    CHECK(out.recordFormat == QStringLiteral("mov"));
    CHECK(out.recordFps == 60);
    CHECK(out.updateMirrorMode == QStringLiteral("mirror"));

    LiquidSegmentedBar seg;
    seg.addTab(QIcon(), QStringLiteral("A"), 0);
    seg.addTab(QIcon(), QStringLiteral("B"), 1);
    seg.addTab(QIcon(), QStringLiteral("C"), 2);
    int lastIdx = -1;
    QObject::connect(&seg, &LiquidSegmentedBar::currentChanged, &seg, [&](int idx) { lastIdx = idx; });
    seg.setCurrentIndex(2, false);
    CHECK(seg.currentIndex() == 2 && lastIdx == 2);
    CHECK(seg.currentData().toInt() == 2);
    dlg.close();
    std::printf("[PASS] testTwoLevelSettingsAndLiquidControls\n");
}

void testUpdaterRoutesAndPayloadValidation() {
    const QString ghUrl = QStringLiteral("https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.0/WhitePin-v1.3.0-win64-Setup.exe");
    const auto rDirect = updater_util::buildDownloadRoutes(ghUrl, QStringLiteral("direct"));
    CHECK(rDirect.size() == 1 && !rDirect[0].isMirror);

    const auto rMirror = updater_util::buildDownloadRoutes(ghUrl, QStringLiteral("mirror"));
    CHECK(rMirror.size() >= 3 && rMirror[0].isMirror && !rMirror.last().isMirror);

    const auto rAuto = updater_util::buildDownloadRoutes(ghUrl, QStringLiteral("auto"));
    CHECK(rAuto.size() == 4);

    // Zero-trust mirror guard: without official checksum or for untrusted URLs, never use third-party mirrors.
    const auto rDirectOnly = updater_util::buildDownloadRoutes(ghUrl, QStringLiteral("mirror"), false);
    CHECK(rDirectOnly.size() == 1 && !rDirectOnly[0].isMirror);
    CHECK(updater_util::isTrustedGitHubUrl(ghUrl));
    CHECK(!updater_util::isTrustedGitHubUrl(QStringLiteral("http://github.com/Baicaioo1/WhitePin/releases/download/v1.3.0/a.exe")));
    CHECK(!updater_util::isTrustedGitHubUrl(QStringLiteral("https://evil.example.com/WhitePin.exe")));
    CHECK(updater_util::buildDownloadRoutes(QStringLiteral("https://evil.example.com/WhitePin.exe"), QStringLiteral("auto")).isEmpty());

    QTemporaryDir tmp;
    CHECK(tmp.isValid());

    const QString goodExe = tmp.filePath(QStringLiteral("test.exe"));
    {
        QFile f(goodExe);
        CHECK(f.open(QIODevice::WriteOnly));
        QByteArray buf(128, '\0');
        buf[0] = 'M'; buf[1] = 'Z';
        f.write(buf);
    }
    CHECK(updater_util::validateDownloadedPayload(goodExe, QStringLiteral("test.exe"), nullptr, 64));

    const QString badHtml = tmp.filePath(QStringLiteral("fake.exe"));
    {
        QFile f(badHtml);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write(QByteArray("<!DOCTYPE html><html><body>502 Bad Gateway</body></html>").repeated(4));
    }
    QString err;
    CHECK(!updater_util::validateDownloadedPayload(badHtml, QStringLiteral("fake.exe"), &err, 64));
    CHECK(!err.isEmpty());

    const QString goodZip = tmp.filePath(QStringLiteral("pkg.zip"));
    {
        QFile f(goodZip);
        CHECK(f.open(QIODevice::WriteOnly));
        QByteArray buf(128, '\0');
        buf[0] = 'P'; buf[1] = 'K'; buf[2] = 0x03; buf[3] = 0x04;
        f.write(buf);
    }
    CHECK(updater_util::validateDownloadedPayload(goodZip, QStringLiteral("pkg.zip"), nullptr, 64));

    const QString goodPkg = tmp.filePath(QStringLiteral("app.pkg"));
    {
        QFile f(goodPkg);
        CHECK(f.open(QIODevice::WriteOnly));
        QByteArray buf(128, '\0');
        buf[0] = 'x'; buf[1] = 'a'; buf[2] = 'r'; buf[3] = '!';
        f.write(buf);
    }
    CHECK(updater_util::validateDownloadedPayload(goodPkg, QStringLiteral("app.pkg"), nullptr, 64));

    const QString goodPkgSha = updater_util::computeFileSha256(goodPkg);
    CHECK(goodPkgSha.size() == 64);
    CHECK(updater_util::validateDownloadedPayload(goodPkg, QStringLiteral("app.pkg"), nullptr, 64, goodPkgSha));
    QString shaErr;
    CHECK(!updater_util::validateDownloadedPayload(goodPkg, QStringLiteral("app.pkg"), &shaErr, 64, QString(64, QLatin1Char('0'))));
    CHECK(shaErr.contains(QStringLiteral("SHA-256")));
    CHECK(updater_util::parseSha256Manifest(
              goodPkgSha + QStringLiteral("  WhitePin-v1.3.4-macos.pkg\n"),
              QStringLiteral("WhitePin-v1.3.4-macos.pkg")) == goodPkgSha);
    CHECK(updater_util::parseSha256Manifest(
              QStringLiteral("sha256:") + goodPkgSha + QLatin1Char('\n'),
              QStringLiteral("WhitePin-v1.3.4-win64-Setup.exe")) == goodPkgSha);
    CHECK(updater_util::parseSha256Manifest(
              goodPkgSha + QStringLiteral("  other.pkg\n"),
              QStringLiteral("WhitePin-v1.3.4-macos.pkg")).isEmpty());

    const QByteArray digestJson = R"({
        "tag_name": "v1.4.0",
        "assets": [
            {"name": "WhitePin-v1.4.0-win64-Setup.exe", "digest": "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", "browser_download_url": "https://github.com/Baicaioo1/WhitePin/releases/download/v1.4.0/WhitePin-v1.4.0-win64-Setup.exe"},
            {"name": "WhitePin-v1.4.0-win64-Setup.exe.sha256", "browser_download_url": "https://github.com/Baicaioo1/WhitePin/releases/download/v1.4.0/WhitePin-v1.4.0-win64-Setup.exe.sha256"},
            {"name": "WhitePin-v1.4.0-macos.pkg", "digest": "sha256:fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210", "browser_download_url": "https://github.com/Baicaioo1/WhitePin/releases/download/v1.4.0/WhitePin-v1.4.0-macos.pkg"},
            {"name": "SHA256SUMS.txt", "browser_download_url": "https://github.com/Baicaioo1/WhitePin/releases/download/v1.4.0/SHA256SUMS.txt"}
        ]
    })";
    const UpdateInfo digestInfo = updater_util::parseGitHubReleaseJson(digestJson, QStringLiteral("1.3.4"), true);
    CHECK(digestInfo.expectedSha256.size() == 64);
    CHECK(!digestInfo.sha256Url.isEmpty());

    const UpdateInfo metaInfo = updater_util::parseReleaseMetaFallback(
        QByteArrayLiteral(R"({"version":"9.9.9"})"),
        QByteArrayLiteral("## v9.9.9 (2026-12-24)\n- Mirror update ok\n"),
        QStringLiteral("1.3.0"),
        true);
    CHECK(metaInfo.error.isEmpty());
    CHECK(metaInfo.hasUpdate);
    CHECK(metaInfo.latestVersion == QStringLiteral("9.9.9"));
    CHECK(metaInfo.releaseNotes.contains(QStringLiteral("Mirror update ok")));

#ifdef Q_OS_WIN
    const QString setupPs = update_installer::buildWindowsSetupScript(
        1234, QStringLiteral("C:/t/s.exe"), QStringLiteral("C:/app/WhitePin.exe"), QStringLiteral("C:/t"), QStringLiteral("C:/dl/s.exe"));
    CHECK(setupPs.contains(QStringLiteral("Wait-Process -Id 1234")));
    CHECK(setupPs.contains(QStringLiteral("--post-update")));
    const QString portPs = update_installer::buildWindowsPortableScript(
        1234, QStringLiteral("C:/t/ext"), QStringLiteral("C:/app"), QStringLiteral("C:/app/WhitePin.exe"), QStringLiteral("C:/t"), QStringLiteral("C:/dl/p.zip"));
    CHECK(portPs.contains(QStringLiteral("$expectedSize")));
    CHECK(portPs.contains(QStringLiteral("--post-update")));
#endif
    std::printf("[PASS] testUpdaterRoutesAndPayloadValidation\n");
}

void testHighFpsMovEncoder() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString movPath = tmp.filePath(QStringLiteral("test_60fps.mov"));

    Mp4Encoder enc;
    QString err;
    const bool ok = enc.open(movPath, 320, 240, 60, &err);
    if (!ok) {
        std::printf("[SKIP] testHighFpsMovEncoder open failed: %s\n", err.toUtf8().constData());
        return;
    }
    for (int i = 0; i < 12; ++i) {
        const bool mismatch = (i == 6);
        QImage frame(mismatch ? 200 : 320, mismatch ? 150 : 240, QImage::Format_ARGB32_Premultiplied);
        frame.fill(QColor(20 + i * 16, 100, 220 - i * 10));
        CHECK(enc.writeFrame(frame, i * 16, 16));
    }
    CHECK(enc.finish());

    QFile f(movPath);
    CHECK(f.open(QIODevice::ReadOnly));
    const QByteArray hdr = f.read(24);
    CHECK(f.size() > 1024);
    CHECK(hdr.mid(4, 4) == QByteArrayLiteral("ftyp"));
    CHECK(hdr.mid(8, 4) == QByteArrayLiteral("qt  "));
    std::printf("[PASS] testHighFpsMovEncoder (%lld bytes)\n", static_cast<long long>(f.size()));
}

void testRecordModesAndWorkerShutdown() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    for (RecordMode m : {RecordMode::Region, RecordMode::Window, RecordMode::FullScreen}) {
        RecordTarget tgt{m, QRect(0, 0, 320, 240), QRect(0, 0, 320, 240), 0, QStringLiteral("Test"), 1.0};
        RecordSession sess(tgt, tmp.path(), QStringLiteral("mov"), 60, true);
        CHECK(sess.mode() == m);
        CHECK(sess.selectedFormat() == QStringLiteral("mov"));
        CHECK(sess.selectedFps() == 60);
        sess.stopAndDiscard();
    }
    for (int i = 0; i < 3; ++i) {
        OcrService ocr;
        TranslateService tr;
        UpdateService upd;
        (void)ocr; (void)tr; (void)upd;
    }
    std::printf("[PASS] testRecordModesAndWorkerShutdown\n");
}

void testPkgCacheAndCleanupLifecycle() {
    // 1. Cache dir never points to ~/Downloads
    const QString defaultDir = update_installer::defaultUpdateCacheDir();
    CHECK(!defaultDir.isEmpty());
    CHECK(!defaultDir.contains(QStringLiteral("/Downloads"), Qt::CaseInsensitive));
#ifdef Q_OS_MACOS
    CHECK(defaultDir.contains(QStringLiteral("/Library/Caches/")));
    CHECK(defaultDir.endsWith(QStringLiteral("/Updates")));
#endif

    // 2. .part -> validate -> atomic rename -> cache_meta.json -> reuse & tamper rejection
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString cacheDir = tmp.path();
    const QString pkgName = QStringLiteral("WhitePin-v1.5.0-macos.pkg");
    const QString pkgPath = QDir(cacheDir).filePath(pkgName);
    const QString partPath = pkgPath + QStringLiteral(".part");

    QByteArray payload(1024, 'A');
    payload[0] = 'x'; payload[1] = 'a'; payload[2] = 'r'; payload[3] = '!';
    {
        QFile pf(partPath);
        CHECK(pf.open(QIODevice::WriteOnly));
        CHECK(pf.write(payload) == payload.size());
    }
    CHECK(update_installer::hasValidPkgHeader(partPath));
    const QString sha = updater_util::computeFileSha256(partPath);
    CHECK(sha.size() == 64);
    CHECK(update_installer::atomicRenameFile(partPath, pkgPath));
    CHECK(!QFileInfo::exists(partPath));
    CHECK(QFileInfo::exists(pkgPath));

    CHECK(update_installer::writeCacheMeta(
        update_installer::CacheMeta{QStringLiteral("1.5.0"), pkgName, payload.size(), sha},
        cacheDir));
    const auto readBack = update_installer::readCacheMeta(cacheDir);
    CHECK(readBack.has_value());
    CHECK(readBack->version == QStringLiteral("1.5.0"));
    CHECK(readBack->assetName == pkgName);
    CHECK(readBack->size == payload.size());
    CHECK(readBack->sha256 == sha);

    // Exact match reuses cache
    CHECK(update_installer::findCachedPackage(QStringLiteral("1.5.0"), pkgName, payload.size(), sha, cacheDir) ==
          QDir::cleanPath(pkgPath));
    // Wrong size or wrong SHA-256 must reject cache
    CHECK(update_installer::findCachedPackage(QStringLiteral("1.5.0"), pkgName, payload.size() + 1, sha, cacheDir).isEmpty());
    CHECK(update_installer::findCachedPackage(QStringLiteral("1.5.0"), pkgName, payload.size(), QString(64, QLatin1Char('0')), cacheDir).isEmpty());

    // 3. Spent package detection & obsolete temp cleanup preserving <= currentVersion .pkg
    const QString oldPkgPath = QDir(cacheDir).filePath(QStringLiteral("WhitePin-v1.3.4-macos.pkg"));
    const QString curPkgPath = QDir(cacheDir).filePath(QStringLiteral("WhitePin-v1.4.0-macos.pkg"));
    const QString strayPart = QDir(cacheDir).filePath(QStringLiteral("WhitePin-v1.4.0-macos.pkg.part"));
    for (const QString& p : {oldPkgPath, curPkgPath, strayPart}) {
        QFile f(p);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write(payload);
    }

    update_installer::cleanupObsoleteCache({}, QStringLiteral("1.4.0"), true, cacheDir);
    CHECK(!QFileInfo::exists(strayPart));       // .part temp cleaned
    CHECK(QFileInfo::exists(oldPkgPath));       // <= current preserved
    CHECK(QFileInfo::exists(curPkgPath));       // <= current preserved
    CHECK(QFileInfo::exists(pkgPath));          // newer cached version preserved via meta

    const auto spent = update_installer::findSpentPackages(QStringLiteral("1.4.0"), cacheDir);
    CHECK(spent.size() == 2);
    CHECK(spent[0].fileName == QStringLiteral("WhitePin-v1.3.4-macos.pkg"));
    CHECK(spent[1].fileName == QStringLiteral("WhitePin-v1.4.0-macos.pkg"));

    // 4. Deleting packages removes .pkg, .part, and stale cache_meta.json and reports freed bytes
    const qint64 freedSpent = update_installer::deletePackageFiles({oldPkgPath, curPkgPath}, cacheDir);
    CHECK(freedSpent == payload.size() * 2);
    CHECK(!QFileInfo::exists(oldPkgPath));
    CHECK(!QFileInfo::exists(curPkgPath));
    CHECK(QFileInfo::exists(QDir(cacheDir).filePath(QStringLiteral("cache_meta.json"))));  // still points to 1.5.0

    const qint64 freedMain = update_installer::deletePackageFiles({pkgPath}, cacheDir);
    CHECK(freedMain == payload.size());
    CHECK(!QFileInfo::exists(pkgPath));
    CHECK(!QFileInfo::exists(QDir(cacheDir).filePath(QStringLiteral("cache_meta.json"))));  // stale meta removed

    // 5. UpdateDialog Entry 1 & Entry 2 UI states + cached pkg primary button
    UpdateDialog dlg(true, false);
    dlg.setAttribute(Qt::WA_DontShowOnScreen, true);

    UpdateInfo cachedInfo;
    cachedInfo.currentVersion = QStringLiteral("1.3.4");
    cachedInfo.latestVersion = QStringLiteral("1.5.0");
    cachedInfo.hasUpdate = true;
    cachedInfo.assetName = pkgName;
    cachedInfo.downloadUrl = QStringLiteral("https://github.com/Baicaioo1/WhitePin/releases/download/v1.5.0/") + pkgName;
    cachedInfo.cachedPackageSize = 15 * 1024 * 1024;
    dlg.setCheckResult(cachedInfo);
    CHECK(dlg.primaryButtonText() == QStringLiteral("打开安装包 (.pkg)"));
    CHECK(dlg.subtitleText().contains(QStringLiteral("15.0 MB")));

    dlg.setPkgInstallReady(pkgPath, QStringLiteral("已就绪"));
    CHECK(dlg.mode() == UpdateDialog::Mode::ReadyToInstall);
    CHECK(dlg.primaryButtonText() == QStringLiteral("打开安装器 (.pkg)"));
    CHECK(dlg.isPkgReadyActionsVisible());

    dlg.setPackageDeletedState(pkgName, 12 * 1024 * 1024);
    CHECK(dlg.mode() == UpdateDialog::Mode::PackageDeleted);
    CHECK(dlg.subtitleText().contains(QStringLiteral("12.0 MB")));

    dlg.setWhatsNewState(QStringLiteral("1.4.0"), QStringLiteral("更新内容"));
    dlg.setSpentPackages({update_installer::CachedPackageItem{curPkgPath, QStringLiteral("WhitePin-v1.4.0-macos.pkg"), 18 * 1024 * 1024}});
    CHECK(dlg.isSpentBannerVisible());
    CHECK(!dlg.isCleanupNoticeVisible());

    dlg.setSpentPackagesCleaned(18 * 1024 * 1024);
    CHECK(!dlg.isSpentBannerVisible());
    CHECK(dlg.isCleanupNoticeVisible());
    CHECK(dlg.cleanupNoticeText().contains(QStringLiteral("18.0 MB")));

    // 6. Settings top bar has no subtitle slogan next to app name
    SettingsDialog sd(defaultAppSettings());
    sd.setAttribute(Qt::WA_DontShowOnScreen, true);
    bool hasBrandSub = false;
    for (QLabel* lbl : sd.findChildren<QLabel*>()) {
        if (lbl->text() == QStringLiteral("偏好设置")) {
            hasBrandSub = true;
        }
    }
    CHECK(!hasBrandSub);

    std::printf("[PASS] testPkgCacheAndCleanupLifecycle\n");
}

void testUiPolishAndScrollRecordUpgrades() {
    // 1. VectorIconEngine renders crisp exact-DPR pixmaps at 1x, 2x, 3x
    const QIcon ico = makeIcon(IconId::Settings, Qt::white, 16);
    const QPixmap pm1 = ico.pixmap(QSize(16, 16), 1.0);
    const QPixmap pm2 = ico.pixmap(QSize(16, 16), 2.0);
    const QPixmap pm3 = ico.pixmap(QSize(16, 16), 3.0);
    CHECK(pm1.size() == QSize(16, 16) && qFuzzyCompare(pm1.devicePixelRatio(), 1.0));
    CHECK(pm2.size() == QSize(32, 32) && qFuzzyCompare(pm2.devicePixelRatio(), 2.0));
    CHECK(pm3.size() == QSize(48, 48) && qFuzzyCompare(pm3.devicePixelRatio(), 3.0));

    // 2. ScrollStitcher::framesNearlyIdentical distinguishes static vs scrolled pages
    QImage fA(200, 160, QImage::Format_ARGB32_Premultiplied);
    fA.fill(QColor(24, 26, 30));
    {
        QPainter p(&fA);
        p.fillRect(20, 30, 140, 24, QColor(220, 230, 245));
    }
    QImage fB = fA.copy();
    QImage fC(200, 160, QImage::Format_ARGB32_Premultiplied);
    fC.fill(QColor(24, 26, 30));
    {
        QPainter p(&fC);
        p.fillRect(20, 90, 140, 24, QColor(220, 230, 245));
    }
    CHECK(ScrollStitcher::framesNearlyIdentical(fA, fB));
    CHECK(!ScrollStitcher::framesNearlyIdentical(fA, fC));

    // 3. SettingsDialog starts compact and keeps top edge anchored when switching categories
    SettingsDialog sd(defaultAppSettings());
    sd.setAttribute(Qt::WA_DontShowOnScreen, true);
    sd.show();
    QCoreApplication::processEvents();
    sd.move(100, 90);
    const int topBefore = sd.geometry().top();
    sd.selectMajorCategory(3);  // 软件更新 -> short page
    QCoreApplication::processEvents();
    const int shortH = sd.height();
    CHECK(sd.geometry().top() == topBefore);
    sd.selectMajorCategory(1);  // 翻译引擎 -> taller page
    QCoreApplication::processEvents();
    CHECK(sd.geometry().top() == topBefore);
    CHECK(sd.height() >= shortH);
    sd.hide();

    // 4. RecordSession exposes new countdown & scale defaults cleanly
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    RecordTarget tgt{RecordMode::Region, QRect(0, 0, 1920, 1080), QRect(0, 0, 960, 540), 0, QString(), 2.0};
    RecordSession sess(tgt, tmp.path(), QStringLiteral("mp4"), 30, true);
    CHECK(sess.selectedCountdownSeconds() == 0);
    CHECK(sess.selectedScalePreset() == 0);

    std::printf("[PASS] testUiPolishAndScrollRecordUpgrades\n");
}

void testScrollStitcherEdgeCases() {
    ScrollStitcher st;
    st.reset(300);
    CHECK(!st.appendFrame(QImage()).matched);
    CHECK(!st.appendFrame(QImage(1, 1, QImage::Format_ARGB32)).matched);
    CHECK(!st.appendFrame(QImage(31, 47, QImage::Format_ARGB32)).matched);
    CHECK(st.previewImage(0, 0).isNull());
    CHECK(st.previewImage(-10, 50).isNull());

    // Solid-color frames must not match or loop.
    QImage solid(200, 300, QImage::Format_ARGB32);
    solid.fill(Qt::white);
    CHECK(st.appendFrame(solid).matched);
    CHECK(!st.appendFrame(solid).matched || st.appendFrame(solid).duplicate);
    QImage diffSz(199, 300, QImage::Format_ARGB32);
    diffSz.fill(Qt::white);
    CHECK(!st.appendFrame(diffSz).matched);

    // Sticky header (40px) + footer (32px) with textured bands and maxHeight == frame height must retain footer.
    st.reset(300);
    auto paintPattern = [](QImage& img, int offsetY) {
        img.fill(Qt::white);
        QPainter p(&img);
        p.save();
        p.setClipRect(QRect(0, 40, img.width(), 228));
        for (int idx = 0; idx < 40; ++idx) {
            const int screenY = 40 + idx * 16 - offsetY;
            if (screenY + 10 < 40 || screenY >= 268) continue;
            const int barW = 70 + (idx * 17) % (img.width() - 96);
            p.fillRect(16, screenY, barW, 10, QColor((idx * 37) % 220, (idx * 73) % 220, (idx * 109) % 220));
        }
        p.restore();
        p.fillRect(0, 0, img.width(), 40, QColor(30, 30, 40));
        p.fillRect(20, 12, 160, 12, QColor(220, 220, 230));
        p.fillRect(0, img.height() - 32, img.width(), 32, QColor(200, 40, 40));
        p.fillRect(20, 274, 160, 8, QColor(250, 240, 240));
    };
    QImage f1(240, 300, QImage::Format_ARGB32);
    QImage f2(240, 300, QImage::Format_ARGB32);
    paintPattern(f1, 0);
    paintPattern(f2, 64);
    st.appendFrame(f1);
    const StitchOutcome o2 = st.appendFrame(f2);
    CHECK(o2.limitReached);
    const QImage res = st.resultImage();
    CHECK(!res.isNull());
    CHECK(QColor(res.pixel(120, res.height() - 6)).red() > 160);
    const QImage pv = st.previewImage(120, 180);
    CHECK(!pv.isNull() && pv.width() <= 120 && pv.height() <= 180);

    std::printf("[PASS] testScrollStitcherEdgeCases\n");
}

void testTranslatorSecurityAndMalformed() {
    TranslateConfig cfg;
    cfg.provider = QStringLiteral("custom_json");
    cfg.apiUrl = QStringLiteral("https://example.com/translate");
    cfg.apiKey = QStringLiteral("sk-SECRET-999");
    cfg.customBody = QStringLiteral(R"({"q": {{text_json}}, "target": "{{target}}", "k": "{{key}}"})");
    const QString hostile = QStringLiteral("leak {{key}} {{target}} \"\\ \n");
    const auto req = translator_util::buildTranslateRequest(cfg, hostile, QStringLiteral("en"));
    CHECK(req.error.isEmpty());
    const QJsonDocument doc = QJsonDocument::fromJson(req.body);
    CHECK(doc.isObject());
    CHECK(doc.object().value(QStringLiteral("q")).toString() == hostile);
    CHECK(!doc.object().value(QStringLiteral("q")).toString().contains(QStringLiteral("sk-SECRET-999")));
    CHECK(doc.object().value(QStringLiteral("k")).toString() == QStringLiteral("sk-SECRET-999"));

    // Malformed payloads & bad JSON paths must never crash.
    for (const QByteArray& bad : {QByteArray(), QByteArray("{"), QByteArray("[]"), QByteArray("null"), QByteArray("<html>502</html>")}) {
        CHECK(!translator_util::parseTranslateResponse(cfg, 200, bad).error.isEmpty());
    }
    CHECK(translator_util::extractJsonPath(QJsonObject{}, QStringLiteral("a..b")).isEmpty());
    CHECK(translator_util::extractJsonPath(QJsonObject{}, QStringLiteral("arr[-1]")).isEmpty());
    CHECK(translator_util::extractJsonPath(QJsonObject{}, QStringLiteral("arr[999999]")).isEmpty());
    CHECK(overlay_translator::unpackTranslatedLines(QStringLiteral("[[[99]]] x [[[0]]] a"), 2).size() == 2);
    CHECK(overlay_translator::unpackTranslatedLines(QString(), 0).isEmpty());

    std::printf("[PASS] testTranslatorSecurityAndMalformed\n");
}

void testTranslateFallbackAndTranslateCapture() {
    // 1. Friendly HTTP 429 / HTML error messages (never dump raw <!DOCTYPE html>)
    TranslateConfig gCfg;
    gCfg.provider = QStringLiteral("google_free");
    gCfg.apiUrl = QStringLiteral("https://translate.googleapis.com/translate_a/single");
    gCfg.targetLang = QStringLiteral("zh-CN");
    const QByteArray html429 = "<!DOCTYPE html PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\"><html><body>Sorry</body></html>";
    const TranslateResult r429 = translator_util::parseTranslateResponse(gCfg, 429, html429);
    CHECK(r429.error.contains(QStringLiteral("HTTP 429")));
    CHECK(r429.error.contains(QStringLiteral("限流")));
    CHECK(!r429.error.contains(QStringLiteral("<!DOCTYPE"), Qt::CaseInsensitive));

    const TranslateResult r403 = translator_util::parseTranslateResponse(gCfg, 403, html429);
    CHECK(r403.error.contains(QStringLiteral("HTTP 403")));
    CHECK(!r403.error.contains(QStringLiteral("<html>"), Qt::CaseInsensitive));

    // 2. Fallback strictly applies to default google_free endpoint only
    const BuiltHttpRequest gReq = translator_util::buildTranslateRequest(gCfg, QStringLiteral("Hello"));
    CHECK(translator_util::shouldFallbackGoogleFreeToMyMemory(gCfg, gReq, 429, QString(), r429));
    CHECK(translator_util::shouldFallbackGoogleFreeToMyMemory(gCfg, gReq, 0, QStringLiteral("timeout"), TranslateResult{}));
    TranslateConfig customMirror = gCfg;
    customMirror.apiUrl = QStringLiteral("https://my-mirror.example.com/translate_a/single");
    const BuiltHttpRequest mirrorReq = translator_util::buildTranslateRequest(customMirror, QStringLiteral("Hello"));
    CHECK(!translator_util::shouldFallbackGoogleFreeToMyMemory(customMirror, mirrorReq, 429, QString(), r429));
    TranslateConfig openaiCfg;
    openaiCfg.provider = QStringLiteral("openai");
    openaiCfg.apiUrl = QStringLiteral("https://api.openai.com/v1/chat/completions");
    openaiCfg.apiKey = QStringLiteral("sk-test");
    const BuiltHttpRequest oaReq = translator_util::buildTranslateRequest(openaiCfg, QStringLiteral("Hello"));
    CHECK(!translator_util::shouldFallbackGoogleFreeToMyMemory(openaiCfg, oaReq, 429, QString(), r429));

    // 3. MyMemory chunking under 420 UTF-8 bytes & response validation
    const QString longUtf8 = QStringLiteral("你好世界 ").repeated(120) + QStringLiteral("\nSecond line");
    const QVector<BuiltHttpRequest> chunks = translator_util::buildMyMemoryFallbackRequests(longUtf8, QStringLiteral("zh-CN"));
    CHECK(chunks.size() >= 2);
    for (const auto& c : chunks) {
        CHECK(c.method == QLatin1String("GET"));
        CHECK(c.url.startsWith(QStringLiteral("https://api.mymemory.translated.net/get?")));
        CHECK(c.url.contains(QStringLiteral("langpair=autodetect|zh-CN")));
        const QUrlQuery q(QUrl(c.url));
        const QString decodedQ = QUrl::fromPercentEncoding(q.queryItemValue(QStringLiteral("q"), QUrl::FullyEncoded).toLatin1());
        CHECK(!decodedQ.isEmpty() && decodedQ.toUtf8().size() <= 420);
    }

    const QByteArray mmOk = R"({"responseData":{"translatedText":"你好世界"},"quotaFinished":false,"responseStatus":200})";
    const TranslateResult mmResOk = translator_util::parseMyMemoryResponse(200, mmOk);
    CHECK(mmResOk.error.isEmpty() && mmResOk.translatedText == QStringLiteral("你好世界"));
    const QByteArray mmQuota = R"({"responseData":{"translatedText":"MYMEMORY WARNING: YOU USED ALL AVAILABLE FREE TRANSLATIONS"},"quotaFinished":true,"responseStatus":429})";
    CHECK(!translator_util::parseMyMemoryResponse(200, mmQuota).error.isEmpty());
    const QByteArray mmWarnOnly = R"({"responseData":{"translatedText":"MYMEMORY WARNING: limit"},"quotaFinished":false,"responseStatus":200})";
    CHECK(!translator_util::parseMyMemoryResponse(200, mmWarnOnly).error.isEmpty());

    // 4. Dedicated translate capture hotkey default, parser, INI & SettingsDialog round-trip
    AppSettings defaults = defaultAppSettings();
#ifdef Q_OS_MACOS
    CHECK(defaults.hotkeyTranslateCapture == QStringLiteral("Alt+2"));
#else
    CHECK(defaults.hotkeyTranslateCapture == QStringLiteral("Alt+F1"));
#endif
    unsigned int mods = 0, vk = 0;
    CHECK(WinHotkeyManager::parseKeySequence(QStringLiteral("Alt+2"), &mods, &vk));
    CHECK(WinHotkeyManager::parseKeySequence(QStringLiteral("Alt+F1"), &mods, &vk));

    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString iniPath = QDir(tmp.path()).filePath(QStringLiteral("whitepin.ini"));
    defaults.hotkeyTranslateCapture = QStringLiteral("Ctrl+Shift+T");
    saveAppSettings(defaults, iniPath);
    const AppSettings reloaded = loadAppSettings(iniPath);
    CHECK(reloaded.hotkeyTranslateCapture == QStringLiteral("Ctrl+Shift+T"));

    SettingsDialog dlg(reloaded);
    dlg.setAttribute(Qt::WA_DontShowOnScreen, true);
    dlg.show();
    QCoreApplication::processEvents();
    CHECK(dlg.currentSettings().hotkeyTranslateCapture == QStringLiteral("Ctrl+Shift+T"));
    dlg.close();

    // 5. CaptureOverlay Intent::Translate enters selection translation immediately on release
    MonitorSnapshot snap;
    snap.image = QImage(400, 300, QImage::Format_ARGB32_Premultiplied);
    snap.image.fill(QColor(245, 246, 250));
    snap.physicalRect = QRect(0, 0, 400, 300);
    snap.logicalRect = QRect(0, 0, 400, 300);
    snap.dpr = 1.0;
    std::vector<DetectedRect> wins;
    UiaElementCache uiaCache;
    CaptureOverlay ov(
        snap, &wins, &uiaCache, nullptr, QStringLiteral("auto"),
        CaptureOverlay::Intent::Translate, 0, QStringLiteral("overlay"), nullptr, gCfg);
    ov.setAttribute(Qt::WA_DontShowOnScreen, true);
    ov.show();
    QCoreApplication::processEvents();

    const QPointF p1(20.0, 20.0);
    const QPointF p2(220.0, 140.0);
    QMouseEvent mPress(QEvent::MouseButtonPress, p1, ov.mapToGlobal(p1.toPoint()),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mMove(QEvent::MouseMove, p2, ov.mapToGlobal(p2.toPoint()),
                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mRel(QEvent::MouseButtonRelease, p2, ov.mapToGlobal(p2.toPoint()),
                     Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&ov, &mPress);
    QCoreApplication::sendEvent(&ov, &mMove);
    QCoreApplication::sendEvent(&ov, &mRel);
    QCoreApplication::processEvents();
    CHECK(ov.hasSelection());
    CHECK(ov.isSelectionTranslateActive());
    ov.close();

    std::printf("[PASS] testTranslateFallbackAndTranslateCapture\n");
}

void testSettingsCorruptedIni() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString path = QDir(tmp.path()).filePath(QStringLiteral("whitepin.ini"));
    {
        QSettings raw(path, QSettings::IniFormat);
        raw.setValue(QStringLiteral("save/jpegQuality"), -50);
        raw.setValue(QStringLiteral("record/fps"), 999);
        raw.setValue(QStringLiteral("translate/provider"), QStringLiteral("bing_free"));
        raw.setValue(QStringLiteral("translate/timeoutSec"), -1);
        raw.setValue(QStringLiteral("translate/temperature"), 99.0);
        raw.sync();
    }
    AppSettings loaded = loadAppSettings(path);
    CHECK(loaded.jpegQuality >= 50 && loaded.jpegQuality <= 100);
    CHECK(loaded.recordFps >= 10 && loaded.recordFps <= 120);
    CHECK(loaded.translateProvider != QLatin1String("bing_free"));
    loaded.translateApiKey = QStringLiteral("sk-perm-test");
    saveAppSettings(loaded, path);
#ifdef Q_OS_UNIX
    const auto perms = QFileInfo(path).permissions();
    CHECK((perms & QFileDevice::ReadGroup) == 0);
    CHECK((perms & QFileDevice::ReadOther) == 0);
#endif
    std::printf("[PASS] testSettingsCorruptedIni\n");
}

void testMacCoordsMixedDpi() {
#ifdef Q_OS_MACOS
    mac_coords::DisplayTopology topo;
    topo.maxDpr = 2.0;
    mac_coords::DisplayCoordInfo d1;
    d1.displayId = 1;
    d1.cgBounds = CGRectMake(0, 0, 1920, 1080);
    d1.dpr = 1.0;
    d1.physicalRect = QRect(0, 0, 1920, 1080);
    mac_coords::DisplayCoordInfo d2;
    d2.displayId = 2;
    d2.cgBounds = CGRectMake(1920, 0, 1440, 900);
    d2.dpr = 2.0;
    d2.physicalRect = QRect(3840, 0, 2880, 1800);
    topo.displays = {d1, d2};

    const QPoint edgePt(d2.physicalRect.right() + 1, 200);
    const mac_coords::DisplayCoordInfo* picked = mac_coords::findDisplayForPhysPoint(topo, edgePt);
    CHECK(picked != nullptr && picked->displayId == 2);

    mac_coords::DisplayTopology empty;
    CHECK(mac_coords::findDisplayForPhysPoint(empty, QPoint(10, 10)) == nullptr);
#endif
    std::printf("[PASS] testMacCoordsMixedDpi\n");
}

void testDomesticFreeAndCompareTranslate() {
    // 1. youdao_free preset, language mapping, HTML entity decoding (no double unescape), and error handling
    const TranslateProviderPreset* ydPreset = translator_util::findProviderPreset(QStringLiteral("youdao_free"));
    CHECK(ydPreset != nullptr);
    CHECK(!ydPreset->needsKey && !ydPreset->needsUrl);
    CHECK(translator_util::mapYoudaoMobileType(QStringLiteral("Hello"), QStringLiteral("zh-CN")) == QLatin1String("AUTO"));
    CHECK(translator_util::mapYoudaoMobileType(QStringLiteral("你好"), QStringLiteral("en")) == QLatin1String("ZH_CN2EN"));
    CHECK(translator_util::mapYoudaoMobileType(QStringLiteral("你好"), QStringLiteral("ja")) == QLatin1String("ZH_CN2JA"));
    CHECK(translator_util::mapYoudaoMobileType(QStringLiteral("Hello"), QStringLiteral("ja")).isEmpty());

    TranslateConfig ydCfg;
    ydCfg.provider = QStringLiteral("youdao_free");
    ydCfg.targetLang = QStringLiteral("zh-CN");
    const BuiltHttpRequest ydReq = translator_util::buildTranslateRequest(ydCfg, QStringLiteral("A < B & C\nLine 2"));
    CHECK(ydReq.error.isEmpty());
    CHECK(ydReq.method == QLatin1String("POST"));
    CHECK(ydReq.url == QStringLiteral("https://m.youdao.com/translate"));
    CHECK(ydReq.contentType.contains(QStringLiteral("application/x-www-form-urlencoded")));
    const QString ydBodyStr = QString::fromUtf8(ydReq.body);
    CHECK(ydBodyStr.startsWith(QStringLiteral("inputtext=")) && ydBodyStr.contains(QStringLiteral("&type=AUTO")));

    const QByteArray ydHtmlOk =
        R"(<html><body><ul id="translateResult"><li>A &lt; B &amp; C &gt; &quot;D&quot; &#39;E&#39; &amp;lt;literal&amp;gt;<br/>第二行</li></ul></body></html>)";
    const TranslateResult ydResOk = translator_util::parseTranslateResponse(ydCfg, 200, ydHtmlOk);
    CHECK(ydResOk.error.isEmpty());
    CHECK(ydResOk.translatedText == QStringLiteral("A < B & C > \"D\" 'E' &lt;literal&gt;\n第二行"));

    const TranslateResult ydResEmpty = translator_util::parseTranslateResponse(ydCfg, 200, "<html><body>empty</body></html>");
    CHECK(!ydResEmpty.error.isEmpty());
    const TranslateResult ydRes500 = translator_util::parseTranslateResponse(ydCfg, 502, "bad gateway");
    CHECK(!ydRes500.error.isEmpty() && ydRes500.error.contains(QStringLiteral("502")));

    // 2. Three display modes persistence + invalid fallback + SettingsDialog combo
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString iniPath = QDir(tmp.path()).filePath(QStringLiteral("whitepin.ini"));
    for (const QString& mode : {QStringLiteral("overlay"), QStringLiteral("compare"), QStringLiteral("popup")}) {
        AppSettings s = defaultAppSettings();
        s.translateDisplayMode = mode;
        saveAppSettings(s, iniPath);
        CHECK(loadAppSettings(iniPath).translateDisplayMode == mode);
    }
    {
        QSettings raw(iniPath, QSettings::IniFormat);
        raw.setValue(QStringLiteral("translate/displayMode"), QStringLiteral("invalid_mode"));
        raw.sync();
    }
    CHECK(loadAppSettings(iniPath).translateDisplayMode == QLatin1String("overlay"));

    SettingsDialog dlg(loadAppSettings(iniPath));
    dlg.setAttribute(Qt::WA_DontShowOnScreen, true);
    int displayComboCount = 0;
    bool hasCompareItem = false;
    for (QComboBox* cb : dlg.findChildren<QComboBox*>()) {
        if (cb->findData(QStringLiteral("compare")) >= 0 &&
            cb->findData(QStringLiteral("overlay")) >= 0 &&
            cb->findData(QStringLiteral("popup")) >= 0) {
            displayComboCount = cb->count();
            hasCompareItem = true;
            break;
        }
    }
    CHECK(hasCompareItem && displayComboCount == 3);

    // 3. computeComparePanelRect placement rules
    const QRectF canvas(0, 0, 1200, 800);
    const QRectF centerSel(300, 350, 260, 140);
    const QRectF abovePanel = overlay_translator::computeComparePanelRect(centerSel, canvas, 12.0, 8.0);
    CHECK(std::abs(abovePanel.width() - centerSel.width()) < 0.5);
    CHECK(std::abs(abovePanel.height() - centerSel.height()) < 0.5);
    CHECK(abovePanel.bottom() <= centerSel.top() - 11.0);
    CHECK(canvas.contains(abovePanel));

    const QRectF topSel(300, 10, 260, 140);
    const QRectF belowPanel = overlay_translator::computeComparePanelRect(topSel, canvas, 12.0, 8.0);
    CHECK(belowPanel.top() >= topSel.bottom() + 11.0);
    CHECK(std::abs(belowPanel.height() - topSel.height()) < 0.5);

    const QRectF tallTopSel(100, 10, 260, 760);
    const QRectF sidePanel = overlay_translator::computeComparePanelRect(tallTopSel, canvas, 12.0, 8.0);
    CHECK(sidePanel.left() >= tallTopSel.right() + 11.0);
    CHECK(canvas.contains(sidePanel));

    const QRectF hugeSel(10, 10, 1180, 780);
    const QRectF scaledPanel = overlay_translator::computeComparePanelRect(hugeSel, canvas, 12.0, 8.0);
    CHECK(!scaledPanel.isEmpty() && canvas.adjusted(4, 4, -4, -4).contains(scaledPanel));

    // 4. CaptureOverlay lazy creation + compare mode rendering bounds + instant overlay <-> compare toggle
    CaptureToolbar tb(CaptureToolbar::Mode::Capture);
    tb.setDefaultTranslateDisplayMode(QStringLiteral("compare"));
    const QStringList alts = tb.alternateTranslateDisplayModes();
    CHECK(alts.size() == 2 && alts.contains(QStringLiteral("overlay")) && alts.contains(QStringLiteral("popup")));

    MonitorSnapshot snap;
    snap.image = QImage(900, 700, QImage::Format_ARGB32_Premultiplied);
    snap.image.fill(QColor(245, 246, 250));
    snap.physicalRect = QRect(0, 0, 900, 700);
    snap.logicalRect = QRect(0, 0, 900, 700);
    snap.dpr = 1.0;
    std::vector<DetectedRect> wins;
    UiaElementCache uiaCache;
    CaptureOverlay ov(
        snap, &wins, &uiaCache, nullptr, QStringLiteral("auto"),
        CaptureOverlay::Intent::Translate, 0, QStringLiteral("compare"), nullptr, ydCfg);
    CHECK(ov.toolbar() == nullptr && ov.translateBar() == nullptr);
    ov.setAttribute(Qt::WA_DontShowOnScreen, true);
    ov.show();
    QCoreApplication::processEvents();

    const QPointF p1(180.0, 320.0);
    const QPointF p2(480.0, 480.0);
    QMouseEvent mPress(QEvent::MouseButtonPress, p1, ov.mapToGlobal(p1.toPoint()),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mMove(QEvent::MouseMove, p2, ov.mapToGlobal(p2.toPoint()),
                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mRel(QEvent::MouseButtonRelease, p2, ov.mapToGlobal(p2.toPoint()),
                     Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&ov, &mPress);
    QCoreApplication::sendEvent(&ov, &mMove);
    QCoreApplication::sendEvent(&ov, &mRel);
    QCoreApplication::processEvents();

    CHECK(ov.hasSelection() && ov.isSelectionTranslateActive());
    CHECK(ov.activeTranslateDisplayMode() == QLatin1String("compare"));
    const QRect selRect = QRect(180, 320, 300, 160);
    const QRectF cmpRect = ov.comparePanelLogicalRect();
    CHECK(!cmpRect.isEmpty());
    CHECK(cmpRect.bottom() <= selRect.top() - 10.0);
    CHECK(std::abs(cmpRect.width() - selRect.width()) < 1.5);
    CHECK(std::abs(cmpRect.height() - selRect.height()) < 1.5);
    CHECK(ov.translateBar() != nullptr && ov.translateBar()->isVisible());
    CHECK(!ov.translateBar()->geometry().intersects(selRect));
    CHECK(!ov.translateBar()->geometry().intersects(cmpRect.toAlignedRect()));

    // Clicking mode switch button flips compare -> overlay instantaneously without exiting translation mode
    QPushButton* switchBtn = nullptr;
    for (QPushButton* b : ov.translateBar()->findChildren<QPushButton*>()) {
        if (b->text() == QStringLiteral("覆盖翻译")) {
            switchBtn = b;
            break;
        }
    }
    CHECK(switchBtn != nullptr);
    switchBtn->click();
    QCoreApplication::processEvents();
    CHECK(ov.isSelectionTranslateActive());
    CHECK(ov.activeTranslateDisplayMode() == QLatin1String("overlay"));

    // Exiting translation mode instantiates toolbar lazily on return to Selected state
    QKeyEvent pressEsc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&ov, &pressEsc);
    QCoreApplication::processEvents();
    CHECK(ov.toolbar() != nullptr && ov.toolbar()->isVisible());
    ov.close();

    // 5. Render typography collision-safety: adjacent left box expanding rightward must not be overwritten by right box
    QImage typoBase(520, 140, QImage::Format_ARGB32_Premultiplied);
    typoBase.fill(QColor(246, 247, 250));
    QVector<OcrQtLine> adjLines(2);
    adjLines[0].text = QStringLiteral("Open");
    adjLines[0].rect = QRectF(20, 30, 80, 32);
    adjLines[1].text = QStringLiteral("Settings");
    adjLines[1].rect = QRectF(150, 30, 140, 32);
    const QStringList adjTrans = {
        QStringLiteral("打开当前项目首选项面板"),
        QStringLiteral("系统设置"),
    };
    const QImage typoOut = overlay_translator::renderTranslatedOverlayImage(typoBase, adjLines, adjTrans, adjLines);
    CHECK(typoOut.size() == typoBase.size());
    CHECK(typoOut.pixelColor(2, 2) == QColor(246, 247, 250));

    // Stacked compare card preserves DPR and stacks translated + divider + original
    QImage stacked = overlay_translator::renderCompareStackedImage(typoBase, typoOut);
    CHECK(stacked.width() == typoBase.width());
    CHECK(stacked.height() == typoBase.height() * 2 + 4);

    std::printf("[PASS] testDomesticFreeAndCompareTranslate\n");
}

void testBlockLayoutAndChunkedTranslation() {
    // 1. Long multi-line text chunks strictly <= 400 chars for youdao_free with 0 line/char loss
    QStringList longLines;
    for (int i = 0; i < 20; ++i) {
        longLines.push_back(QStringLiteral("Paragraph %1: Configure display mode and keep consistent layout typography across every section.").arg(i));
    }
    const QString longText = longLines.join(QLatin1Char('\n'));
    CHECK(longText.size() > 1500);
    const QVector<QStringList> charChunks = translator_util::splitLinesIntoCharChunks(longText, 400);
    CHECK(charChunks.size() >= 4);
    int totalLines = 0;
    for (const QStringList& ch : charChunks) {
        const QString joined = ch.join(QLatin1Char('\n'));
        CHECK(joined.size() <= 400);
        totalLines += ch.size();
    }
    CHECK(totalLines == 20);
    const QVector<BuiltHttpRequest> ydChunks = translator_util::buildYoudaoChunkRequests(longText, QStringLiteral("zh-CN"), 400);
    CHECK(ydChunks.size() == charChunks.size());

    // Single >500-char sentence splits cleanly at punctuation boundaries with no lost characters
    QString singleLong;
    for (int i = 0; i < 12; ++i) {
        singleLong += QStringLiteral("This is sentence number %1 describing exact layout fidelity. ").arg(i);
    }
    singleLong = singleLong.trimmed();
    CHECK(singleLong.size() > 500);
    const QStringList subParts = translator_util::splitLongLineByPunctuation(singleLong, 400);
    CHECK(subParts.size() >= 2);
    for (const QString& sp : subParts) {
        CHECK(sp.size() <= 400);
    }
    CHECK(subParts.join(QLatin1Char(' ')).contains(QStringLiteral("number 0")));
    CHECK(subParts.join(QLatin1Char(' ')).contains(QStringLiteral("number 11")));

    // 2. Mixed CJK+Latin filtering avoids dropping untranslated English words while keeping pure target/tech tokens untouched
    CHECK(overlay_translator::shouldTranslateLine(QStringLiteral("文件 File"), QStringLiteral("zh-CN")));
    CHECK(overlay_translator::shouldTranslateLine(QStringLiteral("口口 Edit"), QStringLiteral("zh-CN")));
    CHECK(overlay_translator::shouldTranslateLine(QStringLiteral("点击 Settings"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("偏好设置"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("12:34"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("100%"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("https://example.com"), QStringLiteral("zh-CN")));
    CHECK(!overlay_translator::shouldTranslateLine(QStringLiteral("PNG 图片"), QStringLiteral("zh-CN")));

    // 3. Paragraph merging vs heading/short menu isolation + untranslated badge pixel preservation
    QImage canvas(680, 420, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(QColor(246, 247, 250));
    OcrQtLine heading;
    heading.text = QStringLiteral("Translation Settings");
    heading.rect = QRectF(32, 24, 320, 38);
    OcrQtLine p1;
    p1.text = QStringLiteral("WhitePin keeps the original screenshot intact and renders a matching");
    p1.rect = QRectF(32, 84, 500, 20);
    OcrQtLine p2;
    p2.text = QStringLiteral("translated layout directly above your selected region so reading");
    p2.rect = QRectF(32, 110, 480, 20);
    OcrQtLine p3;
    p3.text = QStringLiteral("long documents side by side feels natural and clear.");
    p3.rect = QRectF(32, 136, 400, 20);

    // 3 vertical short menu items must stay separate single-line blocks
    OcrQtLine m1{QStringLiteral("File"), QRectF(32, 200, 60, 20), {}};
    OcrQtLine m2{QStringLiteral("Edit"), QRectF(32, 226, 60, 20), {}};
    OcrQtLine m3{QStringLiteral("View"), QRectF(32, 252, 60, 20), {}};

    // Untranslated numeric badge "98%" + colored blue link line
    OcrQtLine badge{QStringLiteral("98%"), QRectF(560, 84, 60, 20), {}};
    OcrQtLine blueLink{QStringLiteral("Open Documentation"), QRectF(32, 310, 220, 22), {}};

    {
        QPainter p(&canvas);
        QFont f(theme::uiFontFamily());
        f.setPixelSize(30);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(QColor(22, 24, 30));
        p.drawText(heading.rect, Qt::AlignLeft | Qt::AlignVCenter, heading.text);

        f.setPixelSize(16);
        f.setWeight(QFont::Normal);
        p.setFont(f);
        for (const OcrQtLine& ln : {p1, p2, p3, m1, m2, m3, badge}) {
            p.drawText(ln.rect, Qt::AlignLeft | Qt::AlignVCenter, ln.text);
        }
        p.setPen(QColor(10, 102, 218));
        p.drawText(blueLink.rect, Qt::AlignLeft | Qt::AlignVCenter, blueLink.text);
    }

    const QVector<OcrQtLine> allCtx = {heading, p1, p2, p3, m1, m2, m3, badge, blueLink};
    const QVector<OcrQtLine> filtered = overlay_translator::filterTranslatableLines(allCtx, QStringLiteral("zh-CN"));
    CHECK(filtered.size() == 8);  // 98% excluded

    const QVector<overlay_translator::TranslationBlock> blocks =
        overlay_translator::buildTranslationBlocks(canvas, filtered, allCtx);
    CHECK(blocks.size() == 6);  // heading + 1 merged paragraph + 3 menus + blue link

    bool foundParagraph = false;
    for (const auto& b : blocks) {
        if (b.sourceLines.size() == 3) {
            foundParagraph = true;
            CHECK(b.mergedText.contains(QStringLiteral("intact and renders a matching translated layout")));
            CHECK(!b.mergedText.contains(QLatin1Char('\n')));
        }
    }
    CHECK(foundParagraph);

    QStringList transBlocks;
    for (const auto& b : blocks) {
        if (b.sourceLines.size() == 3) {
            transBlocks.push_back(QStringLiteral("WhitePin 会完整保留原始截图，并在选区正上方渲染同排版的译文区域，让长文档对照阅读更加自然清晰。"));
        } else if (b.mergedText.contains(QStringLiteral("Translation Settings"))) {
            transBlocks.push_back(QStringLiteral("翻译设置"));
        } else if (b.mergedText == QLatin1String("File")) {
            transBlocks.push_back(QStringLiteral("文件"));
        } else if (b.mergedText == QLatin1String("Edit")) {
            transBlocks.push_back(QStringLiteral("编辑"));
        } else if (b.mergedText == QLatin1String("View")) {
            transBlocks.push_back(QStringLiteral("视图"));
        } else {
            transBlocks.push_back(QStringLiteral("打开文档"));
        }
    }

    const QImage rendered = overlay_translator::renderTranslatedBlocksImage(canvas, blocks, transBlocks, allCtx);
    CHECK(rendered.size() == canvas.size());

    // Untranslated badge "98%" must stay 100% pixel-identical to original screenshot
    for (int y = 84; y <= 104; ++y) {
        for (int x = 560; x <= 620; ++x) {
            CHECK(rendered.pixel(x, y) == canvas.pixel(x, y));
        }
    }

    // Borderless erasure: no gray 1px sticker frame directly around heading patch
    CHECK(rendered.pixelColor(29, 21) == QColor(246, 247, 250));
    CHECK(rendered.pixelColor(28, 40) == QColor(246, 247, 250));

    // Original blue link foreground color is preserved (strong blue dominance)
    int blueInkCount = 0;
    for (int y = 310; y <= 332; ++y) {
        for (int x = 32; x <= 200; ++x) {
            const QColor c = rendered.pixelColor(x, y);
            if (c.blue() > c.red() + 60 && c.blue() > 140) {
                ++blueInkCount;
            }
        }
    }
    CHECK(blueInkCount > 15);

    std::printf("[PASS] testBlockLayoutAndChunkedTranslation\n");
}

void testEncoderAndUpdaterEdgeCases() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    Mp4Encoder enc;
    CHECK(!enc.open(QDir(tmp.path()).filePath(QStringLiteral("bad.mp4")), 0, 0, 30));
    const QString goodPath = QDir(tmp.path()).filePath(QStringLiteral("mono.mp4"));
    if (enc.open(goodPath, 64, 64, 30)) {
        QImage frame(64, 64, QImage::Format_ARGB32);
        frame.fill(QColor(40, 80, 160));
        // Duplicate and backward timestamps must be clamped monotonically without failing AVAssetWriter.
        CHECK(enc.writeFrame(frame, 0, 16));
        CHECK(enc.writeFrame(frame, 0, 16));
        CHECK(enc.writeFrame(frame, 16, 16));
        CHECK(enc.writeFrame(frame, 10, 16));
        CHECK(enc.writeFrame(frame, 32, 16));
        CHECK(enc.finish());
    }

    CHECK(!updater_util::isTrustedGitHubUrl(QStringLiteral("https://github.com.evil.com/Baicaioo1/WhitePin/x")));
    CHECK(!updater_util::isTrustedGitHubUrl(QStringLiteral("https://github.com@evil.com/Baicaioo1/WhitePin/x")));
    CHECK(!updater_util::isTrustedGitHubUrl(QStringLiteral("http://github.com/Baicaioo1/WhitePin/releases")));
    CHECK(updater_util::parseSha256Manifest(QStringLiteral("deadbeef *WhitePin.pkg\r\n"), QStringLiteral("WhitePin.pkg")).isEmpty());

    std::printf("[PASS] testEncoderAndUpdaterEdgeCases\n");
}

void testScrollReliabilitySettingsAndAppPicker() {
    // 1. Scroll capture settings INI round-trip, validation, and SettingsDialog sync
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString iniPath = QDir(tmp.path()).filePath(QStringLiteral("whitepin.ini"));
    {
        AppSettings s = defaultAppSettings();
        CHECK(s.scrollMode == QLatin1String("auto"));
        CHECK(s.scrollSpeed == QLatin1String("medium"));
        CHECK(s.scrollMaxHeight == 24000);
        CHECK(s.scrollCropSidebars);
        CHECK(!s.scrollAutoToTop);
        CHECK(s.scrollAutoStop);

        s.scrollMode = QStringLiteral("manual");
        s.scrollSpeed = QStringLiteral("fast");
        s.scrollMaxHeight = 40000;
        s.scrollCropSidebars = false;
        s.scrollAutoToTop = true;
        s.scrollAutoStop = false;
        saveAppSettings(s, iniPath);

        const AppSettings loaded = loadAppSettings(iniPath);
        CHECK(loaded.scrollMode == QLatin1String("manual"));
        CHECK(loaded.scrollSpeed == QLatin1String("fast"));
        CHECK(loaded.scrollMaxHeight == 40000);
        CHECK(!loaded.scrollCropSidebars);
        CHECK(loaded.scrollAutoToTop);
        CHECK(!loaded.scrollAutoStop);

        SettingsDialog dlg(loaded);
        dlg.setAttribute(Qt::WA_DontShowOnScreen, true);
        const AppSettings fromDlg = dlg.currentSettings();
        CHECK(fromDlg.scrollMode == QLatin1String("manual"));
        CHECK(fromDlg.scrollSpeed == QLatin1String("fast"));
        CHECK(fromDlg.scrollMaxHeight == 40000);
        CHECK(!fromDlg.scrollCropSidebars);
        CHECK(fromDlg.scrollAutoToTop);
        CHECK(!fromDlg.scrollAutoStop);
    }
    {
        QSettings raw(iniPath, QSettings::IniFormat);
        raw.setValue(QStringLiteral("scroll/mode"), QStringLiteral("bogus"));
        raw.setValue(QStringLiteral("scroll/speed"), QStringLiteral("hyper"));
        raw.setValue(QStringLiteral("scroll/maxHeight"), 999999);
        raw.sync();
        const AppSettings clamped = loadAppSettings(iniPath);
        CHECK(clamped.scrollMode == QLatin1String("auto"));
        CHECK(clamped.scrollSpeed == QLatin1String("medium"));
        CHECK(clamped.scrollMaxHeight == 60000);
    }

    // 2. Black-preview regression: frame 1 (!m_bandLocked) must render visible non-black preview
    constexpr int kW = 320;
    constexpr int kViewH = 300;
    constexpr int kStep = 80;
    QImage canvas(kW, 640, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(QColor(246, 248, 252));
    {
        QPainter p(&canvas);
        for (int row = 0; row < 20; ++row) {
            const int y = row * 32;
            const QColor accent((row * 53) % 180 + 40, (row * 97) % 160 + 50, (row * 37) % 180 + 40);
            p.fillRect(16, y + 4, 288, 22, accent);
            p.fillRect(28, y + 9, 80 + (row % 5) * 32, 12, Qt::white);
        }
    }
    ScrollStitcher stitcher;
    stitcher.reset(24000);
    const QImage frame1 = canvas.copy(0, 0, kW, kViewH);
    CHECK(stitcher.appendFrame(frame1).matched);
    const QImage prev1 = stitcher.previewImage(188, 268);
    CHECK(!prev1.isNull());
    int litPixels = 0;
    for (int y = 0; y < prev1.height(); y += 4) {
        for (int x = 0; x < prev1.width(); x += 4) {
            const QRgb px = prev1.pixel(x, y);
            if (qAlpha(px) > 120 && (qRed(px) + qGreen(px) + qBlue(px)) > 60) {
                ++litPixels;
            }
        }
    }
    CHECK(litPixels > 50);

    // 3. Floating-widget immunity: persistent circular button inside scrolling band must not break stitching
    auto drawFloatingButton = [&](QImage& frame) {
        QPainter p(&frame);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(QColor(255, 69, 58));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QRect(kW - 58, kViewH - 58, 36, 36));
    };
    ScrollStitcher floatStitcher;
    floatStitcher.reset(24000);
    QImage f0 = canvas.copy(0, 0, kW, kViewH);
    QImage f1 = canvas.copy(0, kStep, kW, kViewH);
    QImage f2 = canvas.copy(0, kStep * 2, kW, kViewH);
    drawFloatingButton(f0);
    drawFloatingButton(f1);
    drawFloatingButton(f2);
    CHECK(floatStitcher.appendFrame(f0).matched);
    const StitchOutcome o1 = floatStitcher.appendFrame(f1);
    CHECK(o1.matched && std::abs(o1.deltaY - kStep) <= 4);
    const StitchOutcome o2 = floatStitcher.appendFrame(f2);
    CHECK(o2.matched && std::abs(o2.deltaY - kStep) <= 4);
    CHECK(std::abs(floatStitcher.totalHeight() - (kViewH + kStep * 2)) <= 8);

    // 4. AppWindowPickerDialog filtering and selection
    AppWindowPickerDialog picker;
    picker.setAttribute(Qt::WA_DontShowOnScreen, true);
    AppWindowInfo w1{101, 1001, QStringLiteral("Safari"), QStringLiteral("GitHub Release"), QRect(0, 0, 1200, 800), QRect(0, 0, 1200, 800), 1.0, false, QPixmap()};
    AppWindowInfo w2{102, 1002, QStringLiteral("VS Code"), QStringLiteral("scroll_stitcher.cpp"), QRect(0, 0, 1400, 900), QRect(0, 0, 1400, 900), 1.0, true, QPixmap()};
    AppWindowInfo w3{103, 1003, QStringLiteral("WeChat"), QStringLiteral("工作群"), QRect(0, 0, 900, 700), QRect(0, 0, 900, 700), 1.0, false, QPixmap()};
    picker.setWindowsForTesting({w1, w2, w3});
    CHECK(picker.visibleWindowCount() == 3);
    CHECK(picker.selectedWindow().windowId == 101);
    picker.setFilterText(QStringLiteral("stitcher"));
    CHECK(picker.visibleWindowCount() == 1);
    CHECK(picker.selectedWindow().windowId == 102 && picker.selectedWindow().minimized);
    picker.setFilterText(QStringLiteral("wechat"));
    CHECK(picker.visibleWindowCount() == 1);
    CHECK(picker.selectedWindow().windowId == 103);

    // 5. TrayManager unified primary actions block (no separator splitting capture/recording)
    TrayManager tray;
    QMenu* m = tray.menu();
    CHECK(m != nullptr);
    const QStringList expectedTop = {
        QStringLiteral("开始截图"),
        QStringLiteral("翻译截图"),
        QStringLiteral("滚动长截图"),
        QStringLiteral("区域录屏"),
        QStringLiteral("App 窗口录屏"),
        QStringLiteral("全屏录屏"),
        QStringLiteral("GIF 录制"),
    };
    int separators = 0;
    QStringList topTexts;
    bool topAllHaveIcons = true;
    bool secondaryAllNoIcons = true;
    bool foundMorePinsSubmenu = false;
    bool foundMergedUpdate = false;
    bool foundOldVersionRow = false;
    for (QAction* act : m->actions()) {
        if (act->isSeparator()) {
            ++separators;
            continue;
        }
        const QString t = act->text();
        if (separators == 0) {
            topTexts.push_back(t);
            if (act->icon().isNull()) topAllHaveIcons = false;
        } else {
            if (!act->icon().isNull()) secondaryAllNoIcons = false;
        }
        if (t == QStringLiteral("更多贴图操作") && act->menu() != nullptr && act->menu()->actions().size() == 2) {
            foundMorePinsSubmenu = true;
        }
        if (t.startsWith(QStringLiteral("检查更新... (v"))) foundMergedUpdate = true;
        if (t.startsWith(QStringLiteral("WhitePin v"))) foundOldVersionRow = true;
    }
    CHECK(separators == 3);
    CHECK(topTexts == expectedTop);
    CHECK(topAllHaveIcons);
    CHECK(secondaryAllNoIcons);
    CHECK(foundMorePinsSubmenu);
    CHECK(foundMergedUpdate);
    CHECK(!foundOldVersionRow);

    std::printf("[PASS] testScrollReliabilitySettingsAndAppPicker\n");
}

void testCompareOverflowAutostart120FpsAndStability() {
    // 1. canPlaceComparePanelOneToOne distinguishes fitting vs overflowing selections
    const QRectF canvas(0, 0, 1200, 800);
    CHECK(overlay_translator::canPlaceComparePanelOneToOne(QRectF(200, 420, 320, 220), canvas, 12.0, 8.0));
    CHECK(overlay_translator::canPlaceComparePanelOneToOne(QRectF(40, 100, 460, 500), canvas, 12.0, 8.0));
    CHECK(!overlay_translator::canPlaceComparePanelOneToOne(QRectF(120, 80, 960, 640), canvas, 12.0, 8.0));

    // 2. CaptureOverlay shows overflow prompt on huge compare selection, supporting both
    //    "切换覆盖翻译" and "仍要对照"
    MonitorSnapshot snap;
    snap.image = QImage(1200, 800, QImage::Format_ARGB32_Premultiplied);
    snap.image.fill(QColor(240, 244, 250));
    snap.physicalRect = QRect(0, 0, 1200, 800);
    snap.logicalRect = QRect(0, 0, 1200, 800);
    snap.dpr = 1.0;
    std::vector<DetectedRect> wins;
    UiaElementCache uiaCache;
    TranslateConfig cfg;
    cfg.provider = QStringLiteral("google_free");
    cfg.targetLang = QStringLiteral("zh-CN");

    auto dragHugeSelect = [&](CaptureOverlay& ov) {
        const QPointF p1(120.0, 80.0);
        const QPointF p2(1080.0, 720.0);
        QMouseEvent mp(QEvent::MouseButtonPress, p1, ov.mapToGlobal(p1.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent mm(QEvent::MouseMove, p2, ov.mapToGlobal(p2.toPoint()), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent mr(QEvent::MouseButtonRelease, p2, ov.mapToGlobal(p2.toPoint()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&ov, &mp);
        QCoreApplication::sendEvent(&ov, &mm);
        QCoreApplication::sendEvent(&ov, &mr);
        QCoreApplication::processEvents();
    };

    {
        CaptureOverlay ov(
            snap, &wins, &uiaCache, nullptr, QStringLiteral("auto"),
            CaptureOverlay::Intent::Translate, 0, QStringLiteral("compare"), nullptr, cfg);
        ov.setAttribute(Qt::WA_DontShowOnScreen, true);
        ov.show();
        QCoreApplication::processEvents();
        dragHugeSelect(ov);
        CHECK(ov.hasSelection());
        CHECK(ov.isCompareOverflowPromptVisible());
        CHECK(!ov.isSelectionTranslateActive());

        ov.confirmCompareOverflowSwitchToOverlay();
        QCoreApplication::processEvents();
        CHECK(!ov.isCompareOverflowPromptVisible());
        CHECK(ov.isSelectionTranslateActive());
        CHECK(ov.activeTranslateDisplayMode() == QLatin1String("overlay"));
        ov.close();
    }

    {
        CaptureOverlay ov(
            snap, &wins, &uiaCache, nullptr, QStringLiteral("auto"),
            CaptureOverlay::Intent::Translate, 0, QStringLiteral("compare"), nullptr, cfg);
        ov.setAttribute(Qt::WA_DontShowOnScreen, true);
        ov.show();
        QCoreApplication::processEvents();
        dragHugeSelect(ov);
        CHECK(ov.isCompareOverflowPromptVisible());

        ov.confirmCompareOverflowKeep();
        QCoreApplication::processEvents();
        CHECK(!ov.isCompareOverflowPromptVisible());
        CHECK(ov.isSelectionTranslateActive());
        CHECK(ov.activeTranslateDisplayMode() == QLatin1String("compare"));
        ov.close();
    }

    // 3. Autostart & 120 FPS preferences persist cleanly in INI across updates & SettingsDialog
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString iniPath = QDir(tmp.path()).filePath(QStringLiteral("whitepin.ini"));
    AppSettings s = defaultAppSettings();
    s.autostart = true;
    s.autostartElevated = true;
    s.recordFps = 120;
    s.lastSeenVersion = QStringLiteral("1.3.10");
    saveAppSettings(s, iniPath);

    const AppSettings reloaded = loadAppSettings(iniPath);
    CHECK(reloaded.autostart == true);
    CHECK(reloaded.autostartElevated == true);
    CHECK(reloaded.recordFps == 120);

    s.autostart = false;
    saveAppSettings(s, iniPath);
    CHECK(loadAppSettings(iniPath).autostart == false);

    SettingsDialog sd(reloaded);
    sd.setAttribute(Qt::WA_DontShowOnScreen, true);
    sd.show();
    QCoreApplication::processEvents();
    const AppSettings fromDlg = sd.currentSettings();
    CHECK(fromDlg.autostart == true);
    CHECK(fromDlg.recordFps == 120);
    sd.close();

    // 4. 120 FPS H.264 MP4 & MOV encoding + rapid session lifecycle stability check
    for (const QString& ext : {QStringLiteral("mov"), QStringLiteral("mp4")}) {
        const QString vidPath = QDir(tmp.path()).filePath(QStringLiteral("test_120fps.%1").arg(ext));
        Mp4Encoder enc;
        QString err;
        CHECK(enc.open(vidPath, 320, 180, 120, &err));
        QImage frame(320, 180, QImage::Format_ARGB32_Premultiplied);
        for (int i = 0; i < 36; ++i) {
            frame.fill(QColor(20 + (i * 5) % 180, 40, 80 + (i * 3) % 140));
            CHECK(enc.writeFrame(frame, i * 8, 8));
        }
        CHECK(enc.finish());
        CHECK(QFileInfo(vidPath).size() > 1024);
    }

    for (int iter = 0; iter < 5; ++iter) {
        RecordTarget tgt{RecordMode::Region, QRect(0, 0, 640, 360), QRect(0, 0, 320, 180), 0, QString(), 2.0};
        RecordSession sess(tgt, tmp.path(), QStringLiteral("mp4"), 120, true);
        CHECK(sess.selectedFps() == 120);
        sess.stopAndDiscard();
        QCoreApplication::processEvents();
    }

    // 5. Deep near-black glass panel renders cleanly without artifacts across blur/no-blur modes
    QImage glassCanvas(240, 80, QImage::Format_ARGB32_Premultiplied);
    glassCanvas.fill(Qt::transparent);
    {
        QPainter gp(&glassCanvas);
        theme::paintMacGlassPanel(gp, QRectF(0, 0, 240, 80), 8.0);
    }
    const QRgb centerPx = glassCanvas.pixel(120, 40);
    CHECK(qAlpha(centerPx) >= 180 && qAlpha(centerPx) <= 220);
    CHECK(qRed(centerPx) <= 18 && qGreen(centerPx) <= 18 && qBlue(centerPx) <= 22);

    // 6. Toggling autostart switch in SettingsDialog emits autostartToggled immediately
    {
        SettingsDialog autoDlg(defaultAppSettings());
        autoDlg.setAttribute(Qt::WA_DontShowOnScreen, true);
        int toggledCount = 0;
        bool lastOn = false;
        QObject::connect(&autoDlg, &SettingsDialog::autostartToggled, &autoDlg, [&](bool on, bool) {
            ++toggledCount;
            lastOn = on;
        });
        auto* autoSw = autoDlg.findChild<MacSwitch*>(QStringLiteral("AutostartSwitch"));
        CHECK(autoSw != nullptr);
        autoSw->setChecked(!autoSw->isChecked());
        CHECK(toggledCount == 1);
        CHECK(lastOn == autoSw->isChecked());
    }

    std::printf("[PASS] testCompareOverflowAutostart120FpsAndStability\n");
}

}  // namespace

int main(int argc, char* argv[]) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    QApplication app(argc, argv);
    if (auto* st = QStyleFactory::create(QStringLiteral("Fusion"))) {
        app.setStyle(new SmoothControlStyle(st));
    }
    theme::applyDarkFusionPalette(app);
#ifdef Q_OS_MACOS
    app.setFont(QFont(QStringLiteral("PingFang SC"), 13));
#else
    app.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
#endif

    QString filter;
    for (int i = 1; i + 1 < argc; ++i) {
        if (QLatin1String(argv[i]) == QLatin1String("--filter")) {
            filter = QString::fromLocal8Bit(argv[i + 1]);
            break;
        }
    }

    const QVector<QPair<QString, std::function<void()>>> suites = {
        {QStringLiteral("testAnnotationModel"), testAnnotationModel},
        {QStringLiteral("testColorUtils"), testColorUtils},
        {QStringLiteral("testOcrPostProcess"), testOcrPostProcess},
        {QStringLiteral("testCardRenderer"), testCardRenderer},
        {QStringLiteral("testHotkeyParser"), testHotkeyParser},
        {QStringLiteral("testWinOcrSmoke"), testWinOcrSmoke},
        {QStringLiteral("testScrollStitcher"), testScrollStitcher},
        {QStringLiteral("testGifEncoder"), testGifEncoder},
        {QStringLiteral("testMp4Encoder"), testMp4Encoder},
        {QStringLiteral("testTranslatorProviders"), testTranslatorProviders},
        {QStringLiteral("testScrollStitcherSplitPane"), testScrollStitcherSplitPane},
        {QStringLiteral("testGeminiAndGoogleFreeTranslator"), testGeminiAndGoogleFreeTranslator},
        {QStringLiteral("testRoundedCornersAndUiSmoke"), testRoundedCornersAndUiSmoke},
        {QStringLiteral("testTranslatorPresetsAndPrompts"), testTranslatorPresetsAndPrompts},
        {QStringLiteral("testOverlayTranslator"), testOverlayTranslator},
        {QStringLiteral("testHighDpiAnnotationAndPinBrush"), testHighDpiAnnotationAndPinBrush},
        {QStringLiteral("testToolbarContentSizedStyleBar"), testToolbarContentSizedStyleBar},
        {QStringLiteral("testWindowDetectorRectStack"), testWindowDetectorRectStack},
        {QStringLiteral("testTranslatorAdvancedParams"), testTranslatorAdvancedParams},
        {QStringLiteral("testInSelectionTranslateAndExternalPinHoverBar"), testInSelectionTranslateAndExternalPinHoverBar},
        {QStringLiteral("testNumberBadgeAndVisualPreview"), testNumberBadgeAndVisualPreview},
        {QStringLiteral("testOcrSmallDarkAndMultilingual"), testOcrSmallDarkAndMultilingual},
        {QStringLiteral("testTranslatePopupAndSaveDirDialog"), testTranslatePopupAndSaveDirDialog},
        {QStringLiteral("testUpdaterAndDialog"), testUpdaterAndDialog},
        {QStringLiteral("testExternalSmartReselect"), testExternalSmartReselect},
        {QStringLiteral("testTwoLevelSettingsAndLiquidControls"), testTwoLevelSettingsAndLiquidControls},
        {QStringLiteral("testUpdaterRoutesAndPayloadValidation"), testUpdaterRoutesAndPayloadValidation},
        {QStringLiteral("testHighFpsMovEncoder"), testHighFpsMovEncoder},
        {QStringLiteral("testRecordModesAndWorkerShutdown"), testRecordModesAndWorkerShutdown},
        {QStringLiteral("testPkgCacheAndCleanupLifecycle"), testPkgCacheAndCleanupLifecycle},
        {QStringLiteral("testUiPolishAndScrollRecordUpgrades"), testUiPolishAndScrollRecordUpgrades},
        {QStringLiteral("testScrollStitcherEdgeCases"), testScrollStitcherEdgeCases},
        {QStringLiteral("testTranslatorSecurityAndMalformed"), testTranslatorSecurityAndMalformed},
        {QStringLiteral("testTranslateFallbackAndTranslateCapture"), testTranslateFallbackAndTranslateCapture},
        {QStringLiteral("testSettingsCorruptedIni"), testSettingsCorruptedIni},
        {QStringLiteral("testMacCoordsMixedDpi"), testMacCoordsMixedDpi},
        {QStringLiteral("testDomesticFreeAndCompareTranslate"), testDomesticFreeAndCompareTranslate},
        {QStringLiteral("testBlockLayoutAndChunkedTranslation"), testBlockLayoutAndChunkedTranslation},
        {QStringLiteral("testEncoderAndUpdaterEdgeCases"), testEncoderAndUpdaterEdgeCases},
        {QStringLiteral("testScrollReliabilitySettingsAndAppPicker"), testScrollReliabilitySettingsAndAppPicker},
        {QStringLiteral("testCompareOverflowAutostart120FpsAndStability"), testCompareOverflowAutostart120FpsAndStability},
    };

    int ran = 0;
    for (const auto& s : suites) {
        if (!filter.isEmpty() && !s.first.contains(filter, Qt::CaseInsensitive)) {
            continue;
        }
        s.second();
        ++ran;
    }

    std::printf("ALL %d WHITEPIN TEST SUITES PASSED.\n", ran);
    std::fflush(stdout);
    return 0;
}
