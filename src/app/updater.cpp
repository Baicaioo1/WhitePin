#include "app/updater.h"

#include "platform/win_http.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace updater_util {

QString currentVersion() {
#ifdef WHITEPIN_VERSION
    return QStringLiteral(WHITEPIN_VERSION);
#else
    return QStringLiteral("1.1.0");
#endif
}

QVector<int> parseVersion(const QString& tag) {
    QString s = tag.trimmed();
    if (s.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        s = s.mid(1);
    }
    const int sepIdx = s.indexOf(QRegularExpression(QStringLiteral("[-+\\s]")));
    if (sepIdx >= 0) {
        s = s.left(sepIdx);
    }
    const QStringList parts = s.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    QVector<int> out;
    out.reserve(parts.size());
    for (const QString& part : parts) {
        QString digits;
        for (QChar ch : part) {
            if (ch.isDigit()) digits.append(ch);
            else break;
        }
        out.push_back(digits.isEmpty() ? 0 : digits.toInt());
    }
    while (!out.isEmpty() && out.last() == 0 && out.size() > 3) {
        out.pop_back();
    }
    return out;
}

bool isNewerVersion(const QString& candidate, const QString& current) {
    const QVector<int> candParts = parseVersion(candidate);
    const QVector<int> currParts = parseVersion(current);
    const qsizetype n = std::max(candParts.size(), currParts.size());
    for (qsizetype i = 0; i < n; ++i) {
        const int a = (i < candParts.size()) ? candParts[i] : 0;
        const int b = (i < currParts.size()) ? currParts[i] : 0;
        if (a != b) return a > b;
    }
    return false;
}

QString extractCleanReleaseNotes(const QString& rawBody) {
    if (rawBody.trimmed().isEmpty()) {
        return {};
    }

    static const QRegularExpression markerRe(
        QStringLiteral("<!--\\s*WHITEPIN_CHANGELOG_START\\s*-->(.*?)<!--\\s*WHITEPIN_CHANGELOG_END\\s*-->"),
        QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch markerMatch = markerRe.match(rawBody);
    QString text = markerMatch.hasMatch() ? markerMatch.captured(1) : rawBody;

    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));

    if (!markerMatch.hasMatch()) {
        // Strip download/asset tables or HTML comment/anchor noise from raw release markdown
        static const QRegularExpression htmlTagRe(QStringLiteral("<[^>]+>"));
        static const QRegularExpression downloadHeaderRe(
            QStringLiteral("^#{1,4}\\s*(下载|Downloads?|Assets|安装包|校验).*$"),
            QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression mdTableLineRe(
            QStringLiteral("^\\s*\\|.*\\|\\s*$"),
            QRegularExpression::MultilineOption);
        text.remove(htmlTagRe);
        text.remove(downloadHeaderRe);
        text.remove(mdTableLineRe);
    }

    static const QRegularExpression headingRe(QStringLiteral("^#{1,6}\\s+"), QRegularExpression::MultilineOption);
    static const QRegularExpression boldRe(QStringLiteral("\\*\\*(.+?)\\*\\*"));
    static const QRegularExpression multiBlankRe(QStringLiteral("\\n{3,}"));
    text.replace(headingRe, QString());
    text.replace(boldRe, QStringLiteral("\\1"));
    text.replace(multiBlankRe, QStringLiteral("\n\n"));
    return text.trimmed();
}

QString currentReleaseNotes() {
    return QStringLiteral(
        "WhitePin v1.1.1 更新内容：\n\n"
        "• 品牌图标全新升级：与 WhiteDesk 保持一致的满幅蓝底渐变圆角底板（#42B4FF → #525CF0）配合磨砂浮卡与纯白极简图钉。\n"
        "• 新增 Windows 安装版（Setup.exe）：提供桌面快捷方式、开机自启可选项及无损覆盖升级（保留原有配置与密钥），同时保留免安装便携版。\n"
        "• 优化更新体验：安装版与便携版分别智能匹配对应的 .exe 安装程序或 .zip 便携包，并瘦身优化 macOS .dmg 镜像体积。");
}

bool isInstalledPackage() {
#ifdef Q_OS_WIN
    return QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("unins000.exe")));
#else
    return false;
#endif
}

UpdateInfo parseGitHubReleaseJson(const QByteArray& rawJson, const QString& currentVer) {
    return parseGitHubReleaseJson(rawJson, currentVer, isInstalledPackage());
}

UpdateInfo parseGitHubReleaseJson(
    const QByteArray& rawJson,
    const QString& currentVer,
    bool preferWindowsInstaller) {
    UpdateInfo info;
    info.currentVersion = currentVer;
    info.releaseUrl = QString::fromUtf8(kReleasesListUrl);

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(rawJson, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        info.error = QStringLiteral("更新信息解析失败：%1").arg(err.errorString());
        return info;
    }

    const QJsonObject obj = doc.object();
    const QString tag = obj.value(QStringLiteral("tag_name")).toString().trimmed();
    if (tag.isEmpty()) {
        info.error = QStringLiteral("未找到发布版本号信息");
        return info;
    }

    QString cleanTag = tag;
    if (cleanTag.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        cleanTag = cleanTag.mid(1);
    }
    info.latestVersion = cleanTag;
    const QString htmlUrl = obj.value(QStringLiteral("html_url")).toString().trimmed();
    if (!htmlUrl.isEmpty()) {
        info.releaseUrl = htmlUrl;
    }

    info.releaseNotes = extractCleanReleaseNotes(obj.value(QStringLiteral("body")).toString());
    if (info.releaseNotes.isEmpty()) {
        info.releaseNotes = currentReleaseNotes();
    }

    info.hasUpdate = isNewerVersion(cleanTag, currentVer);

    const QJsonArray assets = obj.value(QStringLiteral("assets")).toArray();
#ifdef Q_OS_MACOS
    (void)preferWindowsInstaller;
    const QString preferredExt = QStringLiteral(".dmg");
    const QString fallbackExt = QStringLiteral(".pkg");
#else
    const QString preferredExt = preferWindowsInstaller ? QStringLiteral(".exe") : QStringLiteral(".zip");
    const QString fallbackExt = preferWindowsInstaller ? QStringLiteral(".zip") : QStringLiteral(".exe");
#endif
    QString fallbackUrl;
    QString fallbackName;
    for (const QJsonValue& val : assets) {
        const QJsonObject a = val.toObject();
        const QString name = a.value(QStringLiteral("name")).toString().trimmed();
        const QString dl = a.value(QStringLiteral("browser_download_url")).toString().trimmed();
        if (name.isEmpty() || dl.isEmpty()) continue;
        if (name.endsWith(preferredExt, Qt::CaseInsensitive)) {
            info.assetName = name;
            info.downloadUrl = dl;
            break;
        }
        if (fallbackUrl.isEmpty() && name.endsWith(fallbackExt, Qt::CaseInsensitive)) {
            fallbackName = name;
            fallbackUrl = dl;
        }
    }
    if (info.downloadUrl.isEmpty() && !fallbackUrl.isEmpty()) {
        info.assetName = fallbackName;
        info.downloadUrl = fallbackUrl;
    }
    return info;
}

}  // namespace updater_util

namespace {

UpdateInfo checkViaWebFallback(const QString& currentVer) {
    UpdateInfo info;
    info.currentVersion = currentVer;
    info.releaseUrl = QString::fromUtf8(updater_util::kReleasesWebUrl);

    const std::wstring url = QString::fromUtf8(updater_util::kReleasesWebUrl).toStdWString();
    const std::vector<std::pair<std::wstring, std::wstring>> headers = {
        {L"User-Agent", (QStringLiteral("WhitePin/") + currentVer).toStdWString()},
        {L"Accept", L"text/html,application/xhtml+xml"},
    };
    const win_http::HttpResponse resp = win_http::get(url, headers, 15000);
    if (!resp.error.empty()) {
        info.error = QStringLiteral("检查更新失败：%1").arg(QString::fromUtf8(resp.error.c_str()));
        return info;
    }
    if (resp.statusCode == 404) {
        info.latestVersion = currentVer;
        info.hasUpdate = false;
        info.releaseUrl = QString::fromUtf8(updater_util::kReleasesListUrl);
        info.releaseNotes = updater_util::currentReleaseNotes();
        return info;
    }
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        info.error = QStringLiteral("检查更新服务返回 HTTP %1").arg(resp.statusCode);
        return info;
    }

    const QString html = QString::fromUtf8(resp.body.data(), static_cast<int>(resp.body.size()));
    static const QRegularExpression tagRe(QStringLiteral("/Baicaioo1/WhitePin/releases/tag/(v?[0-9]+\\.[0-9]+(?:\\.[0-9]+)?)"));
    const QRegularExpressionMatch m = tagRe.match(html);
    if (!m.hasMatch()) {
        info.latestVersion = currentVer;
        info.hasUpdate = false;
        info.releaseNotes = updater_util::currentReleaseNotes();
        return info;
    }

    QString ver = m.captured(1);
    if (ver.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        ver = ver.mid(1);
    }
    info.latestVersion = ver;
    info.hasUpdate = updater_util::isNewerVersion(ver, currentVer);
    info.releaseUrl = QStringLiteral("https://github.com/Baicaioo1/WhitePin/releases/tag/v%1").arg(ver);
    info.releaseNotes = info.hasUpdate
        ? QStringLiteral("检测到新版本 v%1，请点击下方“打开发布页”查看详细更新日志并下载安装包。").arg(ver)
        : updater_util::currentReleaseNotes();
    return info;
}

}  // namespace

struct UpdateService::Impl {
    enum class JobKind { CheckLatest, DownloadAsset };
    struct Job {
        JobKind kind = JobKind::CheckLatest;
        quint64 reqId = 0;
        QString url;
        QString filename;
    };

    UpdateService* owner = nullptr;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> queue;
    bool stop = false;
    std::atomic<bool> cancelDownload{false};
    std::thread worker;

    explicit Impl(UpdateService* o) : owner(o) {
        worker = std::thread([this]() { loop(); });
    }

    ~Impl() {
        cancelDownload.store(true);
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop = true;
            queue.clear();
        }
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
    }

    void loop() {
        while (true) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return stop || !queue.empty(); });
                if (stop) break;
                job = std::move(queue.front());
                queue.pop_front();
            }

            if (job.kind == JobKind::CheckLatest) {
                const QString curr = updater_util::currentVersion();
                const std::vector<std::pair<std::wstring, std::wstring>> headers = {
                    {L"User-Agent", (QStringLiteral("WhitePin/") + curr).toStdWString()},
                    {L"Accept", L"application/vnd.github+json"},
                };
                const win_http::HttpResponse resp = win_http::get(
                    QString::fromUtf8(updater_util::kReleasesApiUrl).toStdWString(),
                    headers,
                    15000);

                UpdateInfo info;
                info.currentVersion = curr;
                if (!resp.error.empty()) {
                    info = checkViaWebFallback(curr);
                } else if (resp.statusCode == 404) {
                    // Repository has no published GitHub Release tag yet: treat cleanly as up-to-date.
                    info.latestVersion = curr;
                    info.hasUpdate = false;
                    info.releaseUrl = QString::fromUtf8(updater_util::kReleasesListUrl);
                    info.releaseNotes = updater_util::currentReleaseNotes();
                } else if (resp.statusCode == 403 || resp.statusCode == 429) {
                    info = checkViaWebFallback(curr);
                } else if (resp.statusCode >= 200 && resp.statusCode < 300) {
                    info = updater_util::parseGitHubReleaseJson(
                        QByteArray(resp.body.data(), static_cast<int>(resp.body.size())),
                        curr);
                    if (!info.hasUpdate && info.error.isEmpty()) {
                        info.releaseNotes = updater_util::currentReleaseNotes();
                    }
                } else {
                    info.error = QStringLiteral("检查更新失败 (HTTP %1)").arg(resp.statusCode);
                }

                if (!stop) {
                    emit owner->checkFinished(job.reqId, info);
                }
            } else {
                QString dlDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
                if (dlDir.isEmpty()) {
                    dlDir = QDir::tempPath();
                }
                QDir().mkpath(dlDir);
                QString safeName = QFileInfo(job.filename).fileName();
                if (safeName.isEmpty()) {
                    safeName = QStringLiteral("WhitePin_update.bin");
                }
                const QString destPath = QDir(dlDir).filePath(safeName);

                const QString curr = updater_util::currentVersion();
                const std::vector<std::pair<std::wstring, std::wstring>> headers = {
                    {L"User-Agent", (QStringLiteral("WhitePin/") + curr).toStdWString()},
                    {L"Accept", L"application/octet-stream"},
                };

                auto lastEmit = std::chrono::steady_clock::now();
                const quint64 reqId = job.reqId;
                const win_http::DownloadResult dl = win_http::downloadToFile(
                    job.url.toStdWString(),
                    destPath.toStdWString(),
                    headers,
                    [this, reqId, &lastEmit](uint64_t received, uint64_t total) {
                        if (stop) return;
                        const auto now = std::chrono::steady_clock::now();
                        if ((received < total || total == 0) &&
                            std::chrono::duration_cast<std::chrono::milliseconds>(now - lastEmit).count() < 120) {
                            return;
                        }
                        lastEmit = now;
                        emit owner->downloadProgress(
                            reqId,
                            static_cast<qint64>(received),
                            static_cast<qint64>(total));
                    },
                    &cancelDownload,
                    120000);

                if (!stop) {
                    if (dl.ok) {
                        emit owner->downloadFinished(job.reqId, destPath, QString());
                    } else {
                        emit owner->downloadFinished(
                            job.reqId,
                            QString(),
                            QString::fromUtf8(dl.error.c_str()));
                    }
                }
            }
        }
    }
};

UpdateService::UpdateService(QObject* parent) : QObject(parent) {
    qRegisterMetaType<UpdateInfo>("UpdateInfo");
    m_impl = std::make_unique<Impl>(this);
}

UpdateService::~UpdateService() = default;

quint64 UpdateService::checkLatestAsync() {
    const quint64 id = m_nextId.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->queue.push_back({Impl::JobKind::CheckLatest, id, {}, {}});
    }
    m_impl->cv.notify_one();
    return id;
}

quint64 UpdateService::downloadAssetAsync(const QString& url, const QString& suggestedFilename) {
    m_impl->cancelDownload.store(false);
    const quint64 id = m_nextId.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->queue.push_back({Impl::JobKind::DownloadAsset, id, url, suggestedFilename});
    }
    m_impl->cv.notify_one();
    return id;
}

void UpdateService::cancelDownload() {
    m_impl->cancelDownload.store(true);
}
