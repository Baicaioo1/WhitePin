#pragma once

#include "app/update_installer.h"

#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVector>
#include <atomic>
#include <memory>

struct UpdateInfo {
    QString currentVersion;
    QString latestVersion;
    QString releaseUrl;
    QString downloadUrl;
    QString assetName;
    qint64 assetSize = 0;
    qint64 cachedPackageSize = 0;
    QString expectedSha256;
    QString sha256Url;
    QString releaseNotes;
    bool hasUpdate = false;
    QString error;
};
Q_DECLARE_METATYPE(UpdateInfo)

namespace updater_util {

struct DownloadRoute {
    QString label;
    QString url;
    bool isMirror = false;
};

inline constexpr char kGitHubRepo[] = "Baicaioo1/WhitePin";
inline constexpr char kReleasesApiUrl[] = "https://api.github.com/repos/Baicaioo1/WhitePin/releases/latest";
inline constexpr char kReleasesWebUrl[] = "https://github.com/Baicaioo1/WhitePin/releases/latest";
inline constexpr char kReleasesListUrl[] = "https://github.com/Baicaioo1/WhitePin/releases";

QString currentVersion();
QVector<int> parseVersion(const QString& tag);
bool isNewerVersion(const QString& candidate, const QString& current);
QString extractCleanReleaseNotes(const QString& rawBody);
QString extractReleaseNotesFromWebHtml(const QString& html, const QString& version);
void fillFallbackAssetForVersion(UpdateInfo& info, bool preferWindowsInstaller);
QString currentReleaseNotes();
bool isInstalledPackage();
bool isTrustedGitHubUrl(const QString& url);
QString normalizeSha256Hex(const QString& raw);
QString parseSha256Manifest(const QString& content, const QString& assetName);
QString computeFileSha256(const QString& filePath, QString* errorOut = nullptr);
QVector<DownloadRoute> buildDownloadRoutes(
    const QString& canonicalUrl,
    const QString& mirrorMode,
    bool allowMirrors = true);
bool validateDownloadedPayload(
    const QString& filePath,
    const QString& assetName,
    QString* errorOut = nullptr,
    qint64 minBytesOverride = -1,
    const QString& expectedSha256 = {});
UpdateInfo parseReleaseMetaFallback(
    const QByteArray& metaJson,
    const QByteArray& changelogMd,
    const QString& currentVer,
    bool preferWindowsInstaller);
UpdateInfo parseGitHubReleaseJson(const QByteArray& rawJson, const QString& currentVer);
UpdateInfo parseGitHubReleaseJson(
    const QByteArray& rawJson,
    const QString& currentVer,
    bool preferWindowsInstaller);

}  // namespace updater_util

class UpdateService : public QObject {
    Q_OBJECT

public:
    explicit UpdateService(QObject* parent = nullptr);
    ~UpdateService() override;

    quint64 checkLatestAsync(const QString& mirrorMode = QStringLiteral("auto"));
    quint64 downloadAndInstallAsync(
        const QString& url,
        const QString& suggestedFilename,
        const QString& mirrorMode = QStringLiteral("auto"),
        const QString& expectedSha256 = {},
        const QString& sha256Url = {},
        const QString& targetVersion = {},
        qint64 expectedSize = 0);
    void cancelDownload();

signals:
    void checkFinished(quint64 reqId, const UpdateInfo& info);
    void routeStatusChanged(quint64 reqId, const QString& statusText);
    void downloadProgress(quint64 reqId, qint64 receivedBytes, qint64 totalBytes);
    void installStatusChanged(quint64 reqId, const QString& statusText);
    void updateApplied(quint64 reqId, const update_installer::InstallResult& result);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::atomic<quint64> m_nextId{1};
};
