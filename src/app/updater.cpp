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
    return QStringLiteral("1.2.1");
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

QString extractReleaseNotesFromWebHtml(const QString& html, const QString& version) {
    if (html.trimmed().isEmpty()) {
        return QStringLiteral("检测到新版本 v%1，点击下方“立即更新并重启”即可在应用内自动完成升级。").arg(version);
    }

    static const QRegularExpression mdBodyRe(
        QStringLiteral("<div[^>]*class=\"[^\"]*markdown-body[^\"]*\"[^>]*>([\\s\\S]*?)(?:<h[1-6][^>]*>\\s*(?:Download based on your OS|下载|选择对应系统)|<table\\b|</div>\\s*</div>)"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = mdBodyRe.match(html);
    QString frag = m.hasMatch() ? m.captured(1) : QString();
    if (frag.trimmed().isEmpty()) {
        return QStringLiteral("检测到新版本 v%1，点击下方“立即更新并重启”即可在应用内自动完成升级。").arg(version);
    }

    static const QRegularExpression tableRe(QStringLiteral("<table[\\s\\S]*?</table>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression breakRe(QStringLiteral("(?:<br\\s*/?>|</li>|</p>|</h[1-6]>)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression liRe(QStringLiteral("<li[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tagRe(QStringLiteral("<[^>]+>"));
    frag.remove(tableRe);
    frag.replace(breakRe, QStringLiteral("\n"));
    frag.replace(liRe, QStringLiteral("• "));
    frag.remove(tagRe);

    frag.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    frag.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    frag.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    frag.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    frag.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    frag.replace(QStringLiteral("&#x27;"), QStringLiteral("'"));
    frag.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));

    const QString cleaned = extractCleanReleaseNotes(frag);
    return cleaned.isEmpty()
        ? QStringLiteral("检测到新版本 v%1，点击下方“立即更新并重启”即可在应用内自动完成升级。").arg(version)
        : cleaned;
}

void fillFallbackAssetForVersion(UpdateInfo& info, bool preferWindowsInstaller) {
    QString ver = info.latestVersion.trimmed();
    if (ver.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        ver = ver.mid(1);
    }
    if (ver.isEmpty()) return;

    const QString base = QStringLiteral("https://github.com/%1/releases/download/v%2")
                             .arg(QString::fromUtf8(kGitHubRepo), ver);
#ifdef Q_OS_MACOS
    (void)preferWindowsInstaller;
    if (info.assetName.isEmpty()) {
        info.assetName = QStringLiteral("WhitePin-v%1-macos.pkg").arg(ver);
    }
#else
    if (info.assetName.isEmpty()) {
        info.assetName = preferWindowsInstaller
            ? QStringLiteral("WhitePin-v%1-win64-Setup.exe").arg(ver)
            : QStringLiteral("WhitePin-v%1-win64-portable.zip").arg(ver);
    }
#endif
    if (info.downloadUrl.isEmpty()) {
        info.downloadUrl = base + QLatin1Char('/') + info.assetName;
    }
}

QString currentReleaseNotes() {
    return QStringLiteral(
        "WhitePin v1.2.1 更新内容：\n\n"
        "• 修复 macOS 截图遮罩异常位移与点击错位：改用无边框顶层窗口并在显示前后强制同步 Cocoa 全屏帧，消除菜单栏/刘海导致的 25–38pt 偏移，同时补齐遮罩坐标原点不变性与 Retina/ScreenCaptureKit 采样对齐。\n"
        "• 修复双端贴图与翻译弹窗点击跳动：新增 3px 拖拽防抖死区、左键按压守护与失焦清理，修复 OCR 加载中/标注选择态误拖贴图，以及左上角 (0, 0) 贴图误跳屏幕中心问题。\n"
        "• 重绘应用图标比例：放大底部磨砂截图画面并加入太阳与双峰剪影，缩小纯白图钉移至右上角，保持与 WhiteDesk 家族一致的 92.2% 蓝底圆角底板。");
}

bool isInstalledPackage() {
#ifdef Q_OS_WIN
    const QDir appDir(QCoreApplication::applicationDirPath());
    return QFileInfo::exists(appDir.filePath(QStringLiteral("unins000.exe"))) ||
           QFileInfo::exists(appDir.filePath(QStringLiteral("unins001.exe")));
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
    const QString preferredExt = QStringLiteral(".pkg");
    const QString fallbackExt = QStringLiteral(".dmg");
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
    if (info.hasUpdate) {
        updater_util::fillFallbackAssetForVersion(info, updater_util::isInstalledPackage());
        info.releaseNotes = updater_util::extractReleaseNotesFromWebHtml(html, ver);
    } else {
        info.releaseNotes = updater_util::currentReleaseNotes();
    }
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
                const QString dlDir = update_installer::stagingDir();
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
                    if (!dl.ok) {
                        update_installer::InstallResult failedRes;
                        failedRes.outcome = update_installer::InstallOutcome::Failed;
                        failedRes.message = QString::fromUtf8(dl.error.c_str());
                        emit owner->updateApplied(job.reqId, failedRes);
                    } else {
                        emit owner->installStatusChanged(job.reqId, QStringLiteral("下载完成，正在准备自动更新…"));
                        const update_installer::InstallResult res = update_installer::prepareAndApplyUpdate(
                            destPath,
                            safeName,
                            [this, reqId](const QString& statusText) {
                                if (!stop && !statusText.isEmpty()) {
                                    emit owner->installStatusChanged(reqId, statusText);
                                }
                            });
                        if (!stop) {
                            emit owner->updateApplied(job.reqId, res);
                        }
                    }
                }
            }
        }
    }
};

UpdateService::UpdateService(QObject* parent) : QObject(parent) {
    qRegisterMetaType<UpdateInfo>("UpdateInfo");
    qRegisterMetaType<update_installer::InstallResult>("update_installer::InstallResult");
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

quint64 UpdateService::downloadAndInstallAsync(const QString& url, const QString& suggestedFilename) {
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
