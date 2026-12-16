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

void openScreenRecordingPrivacySettings() {}

void openAccessibilityPrivacySettings() {}
