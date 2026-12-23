#include "platform/platform_permissions.h"

bool isMacPermissionFlowSupported() {
    return false;
}

PlatformPermissionStatus queryPlatformPermissions() {
    return PlatformPermissionStatus{true, true};
}

bool requestScreenRecordingPermission() {
    return true;
}

bool requestAccessibilityPermission() {
    return true;
}

bool resetPlatformPermissions() {
    return false;
}

void openScreenRecordingPrivacySettings() {}

void openAccessibilityPrivacySettings() {}

void revealAppBundleInFinder() {}
