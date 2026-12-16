#pragma once

struct PlatformPermissionStatus {
    bool screenRecording = true;
    bool accessibility = true;
};

bool isMacPermissionFlowSupported();
PlatformPermissionStatus queryPlatformPermissions();
bool requestScreenRecordingPermission();
bool requestAccessibilityPermission();
void openScreenRecordingPrivacySettings();
void openAccessibilityPrivacySettings();
