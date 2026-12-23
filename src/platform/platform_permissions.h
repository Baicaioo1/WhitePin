#pragma once

struct PlatformPermissionStatus {
    bool screenRecording = true;
    bool accessibility = true;
};

bool isMacPermissionFlowSupported();
PlatformPermissionStatus queryPlatformPermissions();
bool requestScreenRecordingPermission();
bool requestAccessibilityPermission();
bool resetPlatformPermissions();
void openScreenRecordingPrivacySettings();
void openAccessibilityPrivacySettings();
void revealAppBundleInFinder();
