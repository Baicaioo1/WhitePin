#include "platform/platform_permissions.h"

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
