#include "platform/win_window_style.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRect>
#include <QTextStream>
#include <QWidget>

#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <mach/mach.h>
#include <cmath>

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
        [nsWin setLevel:NSScreenSaverWindowLevel];
        [nsWin setHidesOnDeactivate:NO];
        [nsWin setMovable:NO];
        [nsWin setMovableByWindowBackground:NO];
        [nsWin setHasShadow:NO];
        [nsWin setIgnoresMouseEvents:NO];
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
            [nsWin setFrame:cocoaFrame display:YES animate:NO];
            const NSRect actual = nsWin.frame;
            if (std::abs(actual.origin.x - cocoaFrame.origin.x) > 0.5 ||
                std::abs(actual.origin.y - cocoaFrame.origin.y) > 0.5) {
                [nsWin setFrameOrigin:cocoaFrame.origin];
            }
        }
    }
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

bool setAutostartEnabled(bool enabled) {
    const QString plistPath = launchAgentPlistPath();
    if (!enabled) {
        return !QFileInfo::exists(plistPath) || QFile::remove(plistPath);
    }

    const QDir dir = QFileInfo(plistPath).dir();
    if (!dir.exists() && !QDir().mkpath(dir.absolutePath())) {
        return false;
    }

    const QString exe = QCoreApplication::applicationFilePath();
    QFile f(plistPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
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
       << "    <string>" << xmlEscape(exe) << "</string>\n"
       << "  </array>\n"
       << "  <key>RunAtLoad</key>\n"
       << "  <true/>\n"
       << "</dict>\n"
       << "</plist>\n";
    return true;
}

bool isAutostartEnabled() {
    return QFileInfo::exists(launchAgentPlistPath());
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
