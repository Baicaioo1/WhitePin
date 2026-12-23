#include "platform/platform_permissions.h"

#include <QProcess>
#import <ApplicationServices/ApplicationServices.h>
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>

bool isMacPermissionFlowSupported() {
    return true;
}

PlatformPermissionStatus queryPlatformPermissions() {
    PlatformPermissionStatus st;
    st.screenRecording = CGPreflightScreenCaptureAccess();
    st.accessibility = AXIsProcessTrusted();
    return st;
}

bool requestScreenRecordingPermission() {
    return CGRequestScreenCaptureAccess();
}

bool requestAccessibilityPermission() {
    NSDictionary* opts = @{(__bridge id)kAXTrustedCheckOptionPrompt : @YES};
    return AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts);
}

bool resetPlatformPermissions() {
    const int sr = QProcess::execute(
        QStringLiteral("/usr/bin/tccutil"),
        {QStringLiteral("reset"), QStringLiteral("ScreenCapture"), QStringLiteral("local.baicai.whitepin")});
    const int ax = QProcess::execute(
        QStringLiteral("/usr/bin/tccutil"),
        {QStringLiteral("reset"), QStringLiteral("Accessibility"), QStringLiteral("local.baicai.whitepin")});
    return (sr == 0 || ax == 0);
}

void openScreenRecordingPrivacySettings() {
    @autoreleasepool {
        NSURL* url = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"];
        [[NSWorkspace sharedWorkspace] openURL:url];
    }
}

void openAccessibilityPrivacySettings() {
    @autoreleasepool {
        NSURL* url = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"];
        [[NSWorkspace sharedWorkspace] openURL:url];
    }
}
