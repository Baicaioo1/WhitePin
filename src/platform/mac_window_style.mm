#include "platform/win_window_style.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QRect>
#include <QTextStream>
#include <QWidget>

#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/QuartzCore.h>
#import <ServiceManagement/ServiceManagement.h>
#import <mach/mach.h>
#include <cmath>
#include <unistd.h>

namespace {

NSWindow* cocoaWindowFromWidget(QWidget* w) {
    if (!w || QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return nil;
    }
    NSView* view = (__bridge NSView*)(reinterpret_cast<void*>(w->winId()));
    return view ? [view window] : nil;
}

QString launchAgentPlistPath() {
    return QDir::homePath() + QStringLiteral("/Library/LaunchAgents/local.baicai.whitepin.plist");
}

QString xmlEscape(const QString& s) {
    QString out = s;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    out.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return out;
}

}  // namespace

void setClickThrough(QWidget* w, bool enabled) {
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) return;
        [nsWin setIgnoresMouseEvents:(enabled ? YES : NO)];
    }
}

void setExcludeFromCapture(QWidget* w, bool exclude) {
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) return;
        [nsWin setSharingType:(exclude ? NSWindowSharingNone : NSWindowSharingReadOnly)];
    }
}

void applyWin11RoundedCorners(QWidget* w, bool, const QColor&) {
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) return;
        [nsWin setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]];
    }
}

void applyWin11DarkWindowChrome(QWidget* w, const QColor&, const QColor&) {
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) return;
        [nsWin setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]];
        if ([nsWin respondsToSelector:@selector(setTitlebarAppearsTransparent:)]) {
            [nsWin setTitlebarAppearsTransparent:YES];
        }
    }
}

void prepareCaptureOverlayWindow(QWidget* w, const QRect& targetLogicalRect) {
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) return;
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        [nsWin setAnimationBehavior:NSWindowAnimationBehaviorNone];
        if (!w->isVisible()) {
            [nsWin setAlphaValue:0.0];
        }
        [nsWin setLevel:NSScreenSaverWindowLevel];
        [nsWin setHidesOnDeactivate:NO];
        [nsWin setCanHide:NO];
        [nsWin setMovable:NO];
        [nsWin setMovableByWindowBackground:NO];
        [nsWin setHasShadow:NO];
        [nsWin setIgnoresMouseEvents:NO];
        [nsWin setAcceptsMouseMovedEvents:YES];
        NSWindowCollectionBehavior behavior = nsWin.collectionBehavior;
        behavior &= ~NSWindowCollectionBehaviorMoveToActiveSpace;
        behavior |= (NSWindowCollectionBehaviorCanJoinAllSpaces |
                     NSWindowCollectionBehaviorFullScreenAuxiliary |
                     NSWindowCollectionBehaviorStationary |
                     NSWindowCollectionBehaviorIgnoresCycle);
        [nsWin setCollectionBehavior:behavior];
        if (!targetLogicalRect.isEmpty()) {
            // Convert Qt global top-left coordinates to Cocoa bottom-left screen coordinates.
            const CGFloat primaryH = CGDisplayBounds(CGMainDisplayID()).size.height;
            const NSRect cocoaFrame = NSMakeRect(
                targetLogicalRect.x(),
                primaryH - (targetLogicalRect.y() + targetLogicalRect.height()),
                targetLogicalRect.width(),
                targetLogicalRect.height());
            [nsWin setFrame:cocoaFrame display:NO animate:NO];
            const NSRect actual = nsWin.frame;
            if (std::abs(actual.origin.x - cocoaFrame.origin.x) > 0.5 ||
                std::abs(actual.origin.y - cocoaFrame.origin.y) > 0.5) {
                [nsWin setFrameOrigin:cocoaFrame.origin];
            }
        }
        [CATransaction commit];
    }
}

void revealCaptureOverlayWindow(QWidget* w, const QRect& targetLogicalRect, bool makeKey) {
    if (!w) return;
    if (QGuiApplication::platformName() != QLatin1String("cocoa")) {
        if (!targetLogicalRect.isEmpty() && w->geometry() != targetLogicalRect) {
            w->setGeometry(targetLogicalRect);
        }
        if (makeKey) {
            w->raise();
            w->activateWindow();
            w->setFocus();
        }
        return;
    }
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) {
            if (makeKey) {
                w->raise();
                w->activateWindow();
                w->setFocus();
            }
            return;
        }
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        [nsWin setAnimationBehavior:NSWindowAnimationBehaviorNone];
        [nsWin setLevel:NSScreenSaverWindowLevel];
        [nsWin setAcceptsMouseMovedEvents:YES];
        if (!targetLogicalRect.isEmpty()) {
            const CGFloat primaryH = CGDisplayBounds(CGMainDisplayID()).size.height;
            const NSRect cocoaFrame = NSMakeRect(
                targetLogicalRect.x(),
                primaryH - (targetLogicalRect.y() + targetLogicalRect.height()),
                targetLogicalRect.width(),
                targetLogicalRect.height());
            [nsWin setFrame:cocoaFrame display:NO animate:NO];
            const NSRect actual = nsWin.frame;
            if (std::abs(actual.origin.x - cocoaFrame.origin.x) > 0.5 ||
                std::abs(actual.origin.y - cocoaFrame.origin.y) > 0.5) {
                [nsWin setFrameOrigin:cocoaFrame.origin];
            }
        }
        [nsWin setAlphaValue:0.0];
        w->repaint();
        if (makeKey) {
            [NSApp activateIgnoringOtherApps:YES];
            [nsWin makeKeyAndOrderFront:nil];
        } else {
            [nsWin orderFrontRegardless];
        }
        [nsWin setAlphaValue:1.0];
        [CATransaction commit];
        if (makeKey) {
            w->setFocus();
        }
    }
}

QPoint captureOverlayOriginOffset(const QWidget* w, const QRect& targetLogicalRect) {
    if (!w) return QPoint(0, 0);
    if (QGuiApplication::platformName() == QLatin1String("cocoa")) {
        @autoreleasepool {
            if (NSWindow* nsWin = cocoaWindowFromWidget(const_cast<QWidget*>(w))) {
                const CGFloat primaryH = CGDisplayBounds(CGMainDisplayID()).size.height;
                const NSRect f = nsWin.frame;
                const int qtX = qRound(f.origin.x);
                const int qtY = qRound(primaryH - (f.origin.y + f.size.height));
                return QPoint(qtX, qtY) - targetLogicalRect.topLeft();
            }
        }
    }
    return w->pos() - targetLogicalRect.topLeft();
}

void prepareFloatingToolWindow(QWidget* w) {
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) return;
        [nsWin setLevel:NSFloatingWindowLevel];
        [nsWin setHidesOnDeactivate:NO];
        [nsWin setMovableByWindowBackground:NO];
        NSWindowCollectionBehavior behavior = nsWin.collectionBehavior;
        behavior &= ~NSWindowCollectionBehaviorCanJoinAllSpaces;
        behavior |= (NSWindowCollectionBehaviorMoveToActiveSpace |
                     NSWindowCollectionBehaviorFullScreenAuxiliary);
        [nsWin setCollectionBehavior:behavior];
    }
}

void activateAppForDialog(QWidget* w) {
    if (!w || QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return;
    }
    @autoreleasepool {
        [NSApp activateIgnoringOtherApps:YES];
        if (NSWindow* nsWin = cocoaWindowFromWidget(w)) {
            [nsWin makeKeyAndOrderFront:nil];
        }
    }
}

void prepareLiquidGlassDialog(QWidget* w) {
    if (!w || QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return;
    }
    w->setAttribute(Qt::WA_TranslucentBackground, true);
    w->setProperty("liquidGlass", true);
}

void applyLiquidGlassBackdrop(QWidget* w, bool) {
    applyWin11DarkWindowChrome(w);
    if (!w || QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return;
    }
    @autoreleasepool {
        NSWindow* nsWin = cocoaWindowFromWidget(w);
        if (!nsWin) return;
        [nsWin setOpaque:NO];
        [nsWin setBackgroundColor:[NSColor clearColor]];
        if ([nsWin respondsToSelector:@selector(setTitlebarAppearsTransparent:)]) {
            [nsWin setTitlebarAppearsTransparent:NO];
        }

        NSView* curContent = [nsWin contentView];
        if (!curContent) return;

        NSVisualEffectView* vev = nil;
        if ([curContent isKindOfClass:[NSVisualEffectView class]] &&
            [curContent.identifier isEqualToString:@"WhitePinGlassBackdrop"]) {
            vev = static_cast<NSVisualEffectView*>(curContent);
        } else {
            // Wrap Qt's QNSView inside a real NSVisualEffectView root so AppKit composites
            // genuine behind-window frosted glass blur underneath Qt's transparent backing store.
            vev = [[NSVisualEffectView alloc] initWithFrame:curContent.frame];
            vev.identifier = @"WhitePinGlassBackdrop";
            vev.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            [nsWin setContentView:vev];

            curContent.frame = vev.bounds;
            curContent.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            curContent.wantsLayer = YES;
            if (curContent.layer) {
                curContent.layer.opaque = NO;
                curContent.layer.backgroundColor = CGColorGetConstantColor(kCGColorClear);
            }
            [vev addSubview:curContent];
        }

        vev.material = NSVisualEffectMaterialUnderWindowBackground;
        vev.blendingMode = NSVisualEffectBlendingModeBehindWindow;
        vev.state = NSVisualEffectStateActive;
        vev.emphasized = NO;
    }
}

bool isProcessElevated() {
    return false;
}

namespace {

bool isRunningFromAppBundle() {
    @autoreleasepool {
        NSString* bundlePath = [[NSBundle mainBundle] bundlePath];
        return bundlePath && [bundlePath hasSuffix:@".app"];
    }
}

bool isSmAppServiceEnabled() {
    if (!isRunningFromAppBundle()) return false;
    @autoreleasepool {
        if (@available(macOS 13.0, *)) {
            return [[SMAppService mainAppService] status] == SMAppServiceStatusEnabled;
        }
    }
    return false;
}

}  // namespace

bool isAutostartElevatedEnabled() {
    return isAutostartEnabled();
}

bool setAutostartEnabled(bool enabled, bool, QString* errorOut) {
    if (errorOut) errorOut->clear();
    const QString plistPath = launchAgentPlistPath();
    const QString domain = QStringLiteral("gui/%1").arg(static_cast<qint64>(::getuid()));

    auto removeLegacyLaunchAgent = [&]() {
        if (QFileInfo::exists(plistPath)) {
            QProcess::execute(QStringLiteral("/bin/launchctl"), {QStringLiteral("bootout"), domain, plistPath});
            QFile::remove(plistPath);
        }
    };

    if (!enabled) {
        if (isRunningFromAppBundle()) {
            @autoreleasepool {
                if (@available(macOS 13.0, *)) {
                    SMAppService* svc = [SMAppService mainAppService];
                    if (svc.status == SMAppServiceStatusEnabled || svc.status == SMAppServiceStatusRequiresApproval) {
                        NSError* err = nil;
                        [svc unregisterAndReturnError:&err];
                    }
                }
            }
        }
        removeLegacyLaunchAgent();
        return !QFileInfo::exists(plistPath);
    }

    // Prefer Apple's native macOS 13+ SMAppService Login Item API when running inside WhitePin.app
    // so WhitePin appears cleanly under "系统设置 → 通用 → 登录项 → 登录时打开" and survives updates.
    if (isRunningFromAppBundle()) {
        @autoreleasepool {
            if (@available(macOS 13.0, *)) {
                SMAppService* svc = [SMAppService mainAppService];
                NSError* err = nil;
                if (svc.status != SMAppServiceStatusEnabled) {
                    [svc registerAndReturnError:&err];
                }
                const SMAppServiceStatus st = svc.status;
                if (st == SMAppServiceStatusEnabled) {
                    removeLegacyLaunchAgent();
                    return true;
                }
                if (st == SMAppServiceStatusRequiresApproval) {
                    removeLegacyLaunchAgent();
                    if (errorOut) {
                        *errorOut = QStringLiteral("已提交登录项注册，请在「系统设置 → 通用 → 登录项」中允许 WhitePin 开机启动");
                    }
                    return true;
                }
            }
        }
    }

    // Fallback for non-bundle / dev launches or when SMAppService is unavailable: LaunchAgent plist
    removeLegacyLaunchAgent();
    const QDir dir = QFileInfo(plistPath).dir();
    if (!dir.exists() && !QDir().mkpath(dir.absolutePath())) {
        if (errorOut) *errorOut = QStringLiteral("无法创建 LaunchAgents 目录");
        return false;
    }

    QString targetExe = QCoreApplication::applicationFilePath();
    QFile f(plistPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (errorOut) *errorOut = QStringLiteral("无法写入自启配置 plist");
        return false;
    }
    QTextStream ts(&f);
    ts << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
       << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
          "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
       << "<plist version=\"1.0\">\n"
       << "<dict>\n"
       << "  <key>Label</key>\n"
       << "  <string>local.baicai.whitepin</string>\n"
       << "  <key>ProgramArguments</key>\n"
       << "  <array>\n"
       << "    <string>" << xmlEscape(targetExe) << "</string>\n"
       << "    <string>--autostart</string>\n"
       << "  </array>\n"
       << "  <key>RunAtLoad</key>\n"
       << "  <true/>\n"
       << "  <key>ProcessType</key>\n"
       << "  <string>Interactive</string>\n"
       << "  <key>LimitLoadToSessionType</key>\n"
       << "  <string>Aqua</string>\n"
       << "</dict>\n"
       << "</plist>\n";
    f.flush();
    f.close();

    QProcess::execute(QStringLiteral("/bin/launchctl"),
                      {QStringLiteral("enable"), QStringLiteral("%1/local.baicai.whitepin").arg(domain)});
    return true;
}

bool isAutostartEnabled() {
    return isSmAppServiceEnabled() || QFileInfo::exists(launchAgentPlistPath());
}

bool isAutostartPathCurrent() {
    if (isRunningFromAppBundle()) {
        // Require native SMAppService login item and no stale legacy LaunchAgent plist.
        return isSmAppServiceEnabled() && !QFileInfo::exists(launchAgentPlistPath());
    }
    const QString plistPath = launchAgentPlistPath();
    QFile f(plistPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const QString content = QString::fromUtf8(f.readAll());
    const QString expected = QStringLiteral("<string>%1</string>").arg(xmlEscape(QCoreApplication::applicationFilePath()));
    return content.contains(expected);
}

bool relaunchElevated() {
    @autoreleasepool {
        NSURL* bundleUrl = [[NSBundle mainBundle] bundleURL];
        NSString* bundlePath = bundleUrl ? [[bundleUrl URLByStandardizingPath] path] : nil;
        const QString target = (bundlePath && [bundlePath hasSuffix:@".app"])
            ? QString::fromNSString(bundlePath)
            : QCoreApplication::applicationFilePath();
        return QProcess::startDetached(
            QStringLiteral("/bin/sh"),
            {QStringLiteral("-c"),
             QStringLiteral("sleep 0.5; /usr/bin/open \"$1\" --args --post-update"),
             QStringLiteral("_"),
             target});
    }
}

double currentProcessWorkingSetMB() {
    mach_task_basic_info info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                  reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) {
        return static_cast<double>(info.resident_size) / (1024.0 * 1024.0);
    }
    return 0.0;
}
