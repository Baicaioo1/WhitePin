#include <QApplication>
#include <QCoreApplication>
#include <QEventLoop>
#include <QFont>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QStyleFactory>
#include <QTimer>
#include <cstdio>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "app/app_controller.h"
#include "app/single_instance.h"
#include "ocr/ocr_worker.h"
#include "pin/pin_window.h"
#include "platform/win_capture.h"
#include "platform/win_window_detector.h"
#include "platform/win_window_style.h"
#include "ui/glass_controls.h"
#include "ui/theme.h"

namespace {

int runSelfCheck() {
#ifdef Q_OS_WIN
    const HANDLE hOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
    const bool hasValidStdout =
        (hOut != nullptr && hOut != INVALID_HANDLE_VALUE && ::GetFileType(hOut) != FILE_TYPE_UNKNOWN);
    if (!hasValidStdout && ::AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* dummy = nullptr;
        freopen_s(&dummy, "CONOUT$", "w", stdout);
        freopen_s(&dummy, "CONOUT$", "w", stderr);
    }
#endif

    bool ok = true;

    // 1. Multi-monitor physical desktop capture
    const DesktopSnapshot desktop = captureAllMonitors();
    std::printf("qt_screens=%d detected_monitors=%zu monitors=%zu capture_err=%u virtual=(%d,%d %dx%d)\n",
                static_cast<int>(QGuiApplication::screens().size()),
                desktop.detectedMonitorCount,
                desktop.monitors.size(),
                desktop.lastError,
                desktop.virtualPhysicalRect.x(),
                desktop.virtualPhysicalRect.y(),
                desktop.virtualPhysicalRect.width(),
                desktop.virtualPhysicalRect.height());
    if (desktop.monitors.empty()) {
        std::printf("FAIL: no monitors captured\n");
        ok = false;
    } else {
        for (size_t i = 0; i < desktop.monitors.size(); ++i) {
            const auto& m = desktop.monitors[i];
            std::printf("  monitor[%zu]: %s phys=%dx%d logical=%dx%d dpr=%.2f imageNull=%d\n",
                        i,
                        m.deviceName.toUtf8().constData(),
                        m.physicalRect.width(), m.physicalRect.height(),
                        m.logicalRect.width(), m.logicalRect.height(),
                        m.dpr,
                        m.image.isNull() ? 1 : 0);
            if (m.image.isNull() || m.physicalRect.width() <= 0 || m.physicalRect.height() <= 0) {
                ok = false;
            }
        }
    }

    // 2. Window snapshot
    const auto windows = snapshotVisibleWindows(static_cast<uint32_t>(QCoreApplication::applicationPid()));
    std::printf("windows=%zu\n", windows.size());
    if (windows.empty()) {
        std::printf("FAIL: no windows detected\n");
        ok = false;
    }

    // 3. OCR languages + worker lifecycle
    const auto langs = OcrService::availableLanguages();
    std::printf("ocr_languages=%d\n", static_cast<int>(langs.size()));
    {
        OcrService ocr;
        QImage testImg(320, 90, QImage::Format_ARGB32_Premultiplied);
        testImg.fill(Qt::white);
        QPainter p(&testImg);
        p.setPen(Qt::black);
        p.setFont(QFont(QStringLiteral("Segoe UI"), 24, QFont::Bold));
        p.drawText(testImg.rect(), Qt::AlignCenter, QStringLiteral("WhitePin 2026"));
        p.end();

        bool gotSignal = false;
        QEventLoop loop;
        QObject::connect(&ocr, &OcrService::ocrFinished, &loop, [&](quint64, const OcrQtResult& res) {
            gotSignal = true;
            std::printf("ocr_smoke: lines=%d lang_count=%d err_empty=%d\n",
                        static_cast<int>(res.lines.size()),
                        static_cast<int>(langs.size()),
                        res.error.isEmpty() ? 1 : 0);
            loop.quit();
        });
        ocr.recognizeAsync(testImg, QStringLiteral("auto"));
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
        if (!gotSignal) {
            std::printf("FAIL: OcrService timed out\n");
            ok = false;
        }
    }

    // 4. PinWindow render & destroy
    {
        QImage sample(120, 80, QImage::Format_ARGB32_Premultiplied);
        sample.fill(QColor(46, 154, 214));
        auto* pin = new PinWindow(sample, nullptr, QStringLiteral("auto"), QStringLiteral("close"));
        pin->move(-2000, -2000);
        pin->show();
        pin->repaint();
        QCoreApplication::processEvents();
        pin->close();
        QCoreApplication::processEvents();
        std::printf("pin_window=ok\n");
    }

    // 5. Working set memory
    const double memMb = currentProcessWorkingSetMB();
    std::printf("working_set_mb=%.2f\n", memMb);
    std::fflush(stdout);

    return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char* argv[]) {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);
    if (auto* st = QStyleFactory::create(QStringLiteral("Fusion"))) {
        app.setStyle(new SmoothControlStyle(st));
    }
    theme::applyDarkFusionPalette(app);
    QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
    QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
#ifdef Q_OS_MACOS
    app.setFont(QFont(QStringLiteral("PingFang SC"), 13));
#else
    app.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
#endif
    app.setApplicationName(QStringLiteral("WhitePin"));
    app.setOrganizationName(QStringLiteral("WhitePin"));
    app.setWindowIcon(QIcon(QStringLiteral(":/app_icon.png")));
    app.setQuitOnLastWindowClosed(false);

    bool postUpdate = false;
    bool fromAutostart = false;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--self-check")) {
            return runSelfCheck();
        }
        if (arg == QLatin1String("--post-update")) {
            postUpdate = true;
        } else if (arg == QLatin1String("--autostart")) {
            fromAutostart = true;
        }
    }

    SingleInstanceGuard guard(QStringLiteral("Local\\WhitePin_SingleInstance_Mutex"), postUpdate ? 4500 : 0);
    if (!guard.isPrimary()) {
        return 0;
    }

    AppController controller;
    controller.start(fromAutostart, postUpdate);
    return app.exec();
}
