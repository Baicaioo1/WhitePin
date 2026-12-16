#pragma once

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
    QString releaseNotes;
    bool hasUpdate = false;
    QString error;
};
Q_DECLARE_METATYPE(UpdateInfo)

namespace updater_util {

inline constexpr char kGitHubRepo[] = "Baicaioo1/WhitePin";
inline constexpr char kReleasesApiUrl[] = "https://api.github.com/repos/Baicaioo1/WhitePin/releases/latest";
inline constexpr char kReleasesWebUrl[] = "https://github.com/Baicaioo1/WhitePin/releases/latest";
inline constexpr char kReleasesListUrl[] = "https://github.com/Baicaioo1/WhitePin/releases";

QString currentVersion();
QVector<int> parseVersion(const QString& tag);
bool isNewerVersion(const QString& candidate, const QString& current);
QString extractCleanReleaseNotes(const QString& rawBody);
QString currentReleaseNotes();
bool isInstalledPackage();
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

    quint64 checkLatestAsync();
    quint64 downloadAssetAsync(const QString& url, const QString& suggestedFilename);
    void cancelDownload();

signals:
    void checkFinished(quint64 reqId, const UpdateInfo& info);
    void downloadProgress(quint64 reqId, qint64 receivedBytes, qint64 totalBytes);
    void downloadFinished(quint64 reqId, const QString& filePath, const QString& error);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::atomic<quint64> m_nextId{1};
};
