#include "app/updater.h"

#include "platform/win_http.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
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
    return QStringLiteral("1.3.0");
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
        "WhitePin v1.3.0 更新内容：\n\n"
        "• 选区外智能重选：框选后移动鼠标至选区外仍实时识别窗口与控件并虚线高亮，支持 Tab/滚轮切换层级、单击直切、拖拽重画。\n"
        "• 统一白底蓝标图标：对齐 WhiteSee 家族规范与 macOS/Windows 82.8% 圆角底板比例，蓝渐变风景卡片搭配高对比蓝色图钉。\n"
        "• 双层设置栏与 Apple 液态玻璃 UI：顶部大类胶囊切换 + 左侧小类导航，全面升级弹性动画开关、滑动分段栏与毛玻璃质感。\n"
        "• 热更新全面提速：支持首次启动自动检查、自动测速优选国内镜像（ghfast/gh-proxy/wget.la/jsDelivr）及安装包校验，确保更新完成后再重启。\n"
        "• 启动与权限拉高：Windows 支持高权限计划任务免 UAC 自启与一键管理员重启；macOS 优化 LaunchAgents 交互会话启动与权限重启引导。\n"
        "• 高帧率 MOV 与三模式录屏：支持 15/24/30/60 FPS 与 MOV/MP4/GIF 输出；新增框选区域、App 窗口（硬件隔离/实时跟随）、全局全屏三种录制模式。\n"
        "• 稳定性与防崩溃加固：修复后台线程竞态、macOS 下载回调生命周期、保存弹窗重入及单实例重启窗口。");
}

QVector<DownloadRoute> buildDownloadRoutes(const QString& canonicalUrl, const QString& mirrorMode) {
    QVector<DownloadRoute> routes;
    const QString clean = canonicalUrl.trimmed();
    if (clean.isEmpty()) return routes;

    const QString mode = mirrorMode.trimmed().toLower();
    const bool isGitHubUrl = clean.startsWith(QLatin1String("https://github.com/"), Qt::CaseInsensitive) ||
                             clean.startsWith(QLatin1String("https://objects.githubusercontent.com/"), Qt::CaseInsensitive);
    const DownloadRoute direct{QStringLiteral("直连 GitHub"), clean, false};

    if (!isGitHubUrl || mode == QLatin1String("direct")) {
        routes.push_back(direct);
        return routes;
    }

    const QVector<DownloadRoute> mirrors = {
        {QStringLiteral("加速线路 1 (ghfast)"), QStringLiteral("https://ghfast.top/") + clean, true},
        {QStringLiteral("加速线路 2 (gh-proxy)"), QStringLiteral("https://gh-proxy.com/") + clean, true},
        {QStringLiteral("加速线路 3 (wget.la)"), QStringLiteral("https://wget.la/") + clean, true},
    };

    if (mode == QLatin1String("mirror")) {
        routes = mirrors;
        routes.push_back(direct);
    } else {
        routes.push_back(direct);
        for (const auto& m : mirrors) routes.push_back(m);
    }
    return routes;
}

bool validateDownloadedPayload(
    const QString& filePath,
    const QString& assetName,
    QString* errorOut,
    qint64 minBytesOverride) {
    const QFileInfo fi(filePath);
    const qint64 minBytes = (minBytesOverride >= 0) ? minBytesOverride : (512LL * 1024LL);
    if (!fi.exists() || !fi.isFile() || fi.size() < minBytes) {
        if (errorOut) *errorOut = QStringLiteral("下载文件体积异常（%1 字节）").arg(fi.size());
        return false;
    }

    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("无法读取下载文件进行校验");
        return false;
    }
    const QByteArray head = f.read(64);
    f.close();

    const QString lowerHead = QString::fromLatin1(head).trimmed().toLower();
    if (lowerHead.startsWith(QLatin1String("<!doctype")) ||
        lowerHead.startsWith(QLatin1String("<html")) ||
        lowerHead.startsWith(QLatin1String("{\"message\""))) {
        if (errorOut) *errorOut = QStringLiteral("线路返回了网页或错误响应，而非安装包");
        return false;
    }

    const QString targetName = assetName.isEmpty() ? fi.fileName() : assetName;
    if (targetName.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) {
        if (head.size() < 2 || head[0] != 'M' || head[1] != 'Z') {
            if (errorOut) *errorOut = QStringLiteral("Windows 安装包头校验失败（非 MZ 可执行文件）");
            return false;
        }
    } else if (targetName.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)) {
        if (head.size() < 4 || head[0] != 'P' || head[1] != 'K' || head[2] != 0x03 || head[3] != 0x04) {
            if (errorOut) *errorOut = QStringLiteral("便携压缩包头校验失败（非 ZIP 文件）");
            return false;
        }
    } else if (targetName.endsWith(QLatin1String(".pkg"), Qt::CaseInsensitive)) {
        if (head.size() < 4 || head.left(4) != QByteArrayLiteral("xar!")) {
            if (errorOut) *errorOut = QStringLiteral("macOS 安装包头校验失败（非 xar/pkg 文件）");
            return false;
        }
    }
    return true;
}

UpdateInfo parseReleaseMetaFallback(
    const QByteArray& metaJson,
    const QByteArray& changelogMd,
    const QString& currentVer,
    bool preferWindowsInstaller) {
    UpdateInfo info;
    info.currentVersion = currentVer;
    info.releaseUrl = QString::fromUtf8(kReleasesListUrl);

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(metaJson, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        info.error = QStringLiteral("镜像元数据解析失败");
        return info;
    }
    QString ver = doc.object().value(QStringLiteral("version")).toString().trimmed();
    if (ver.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) ver = ver.mid(1);
    if (ver.isEmpty()) {
        info.error = QStringLiteral("镜像元数据缺少版本号");
        return info;
    }

    info.latestVersion = ver;
    info.hasUpdate = isNewerVersion(ver, currentVer);
    info.releaseUrl = QStringLiteral("https://github.com/%1/releases/tag/v%2")
                          .arg(QString::fromUtf8(kGitHubRepo), ver);
    if (info.hasUpdate) {
        fillFallbackAssetForVersion(info, preferWindowsInstaller);
        const QString cl = QString::fromUtf8(changelogMd);
        const QRegularExpression secRe(
            QStringLiteral("^##\\s+v?%1\\b[^\\n]*\\n([\\s\\S]*?)(?=\\n##\\s+v?\\d|\\Z)")
                .arg(QRegularExpression::escape(ver)),
            QRegularExpression::MultilineOption);
        const QRegularExpressionMatch m = secRe.match(cl);
        info.releaseNotes = m.hasMatch()
            ? extractCleanReleaseNotes(m.captured(1))
            : QStringLiteral("检测到新版本 v%1，点击下方“立即更新并重启”即可通过加速线路自动升级。").arg(ver);
    } else {
        info.releaseNotes = currentReleaseNotes();
    }
    return info;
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

UpdateInfo checkViaMirrorMetadata(const QString& currentVer) {
    const std::vector<std::pair<std::wstring, std::wstring>> headers = {
        {L"User-Agent", (QStringLiteral("WhitePin/") + currentVer).toStdWString()},
        {L"Accept", L"application/json,text/plain,*/*"},
    };
    const QStringList bases = {
        QStringLiteral("https://cdn.jsdelivr.net/gh/Baicaioo1/WhitePin@main"),
        QStringLiteral("https://fastly.jsdelivr.net/gh/Baicaioo1/WhitePin@main"),
    };
    UpdateInfo lastErr;
    lastErr.currentVersion = currentVer;
    lastErr.error = QStringLiteral("镜像检查更新不可用");
    for (const QString& base : bases) {
        const win_http::HttpResponse metaResp = win_http::get(
            (base + QStringLiteral("/docs/release_meta.json")).toStdWString(),
            headers,
            6000);
        if (!metaResp.error.empty() || metaResp.statusCode < 200 || metaResp.statusCode >= 300) {
            continue;
        }
        const win_http::HttpResponse clResp = win_http::get(
            (base + QStringLiteral("/CHANGELOG.md")).toStdWString(),
            headers,
            6000);
        UpdateInfo parsed = updater_util::parseReleaseMetaFallback(
            QByteArray(metaResp.body.data(), static_cast<int>(metaResp.body.size())),
            (clResp.error.empty() && clResp.statusCode >= 200 && clResp.statusCode < 300)
                ? QByteArray(clResp.body.data(), static_cast<int>(clResp.body.size()))
                : QByteArray(),
            currentVer,
            updater_util::isInstalledPackage());
        if (parsed.error.isEmpty()) {
            return parsed;
        }
        lastErr = parsed;
    }
    return lastErr;
}

UpdateInfo checkViaGitHubApi(const QString& curr, int timeoutMs) {
    const std::vector<std::pair<std::wstring, std::wstring>> headers = {
        {L"User-Agent", (QStringLiteral("WhitePin/") + curr).toStdWString()},
        {L"Accept", L"application/vnd.github+json"},
    };
    const win_http::HttpResponse resp = win_http::get(
        QString::fromUtf8(updater_util::kReleasesApiUrl).toStdWString(),
        headers,
        timeoutMs);

    UpdateInfo info;
    info.currentVersion = curr;
    if (!resp.error.empty()) {
        info.error = QString::fromUtf8(resp.error.c_str());
        return info;
    }
    if (resp.statusCode == 404) {
        info.latestVersion = curr;
        info.hasUpdate = false;
        info.releaseUrl = QString::fromUtf8(updater_util::kReleasesListUrl);
        info.releaseNotes = updater_util::currentReleaseNotes();
        return info;
    }
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        info.error = QStringLiteral("HTTP %1").arg(resp.statusCode);
        return info;
    }
    info = updater_util::parseGitHubReleaseJson(
        QByteArray(resp.body.data(), static_cast<int>(resp.body.size())),
        curr);
    if (!info.hasUpdate && info.error.isEmpty()) {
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
        QString mirrorMode;
    };

    UpdateService* owner = nullptr;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::atomic<bool> stop{false};
    std::atomic<bool> cancelDownload{false};
    std::thread worker;

    explicit Impl(UpdateService* o) : owner(o) {
        worker = std::thread([this]() { loop(); });
    }

    ~Impl() {
        cancelDownload.store(true);
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop.store(true);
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
                cv.wait(lock, [this]() { return stop.load() || !queue.empty(); });
                if (stop.load()) break;
                job = std::move(queue.front());
                queue.pop_front();
            }

            if (job.kind == JobKind::CheckLatest) {
                const QString curr = updater_util::currentVersion();
                const QString mode = job.mirrorMode.trimmed().toLower();
                UpdateInfo info;

                if (mode == QLatin1String("mirror")) {
                    info = checkViaMirrorMetadata(curr);
                    if (!info.error.isEmpty()) {
                        info = checkViaGitHubApi(curr, 8000);
                    }
                    if (!info.error.isEmpty()) {
                        info = checkViaWebFallback(curr);
                    }
                } else if (mode == QLatin1String("direct")) {
                    info = checkViaGitHubApi(curr, 10000);
                    if (!info.error.isEmpty()) {
                        info = checkViaWebFallback(curr);
                    }
                } else {
                    info = checkViaGitHubApi(curr, 7000);
                    if (!info.error.isEmpty()) {
                        info = checkViaWebFallback(curr);
                    }
                    if (!info.error.isEmpty()) {
                        UpdateInfo mirrorInfo = checkViaMirrorMetadata(curr);
                        if (mirrorInfo.error.isEmpty()) {
                            info = mirrorInfo;
                        }
                    }
                }

                if (!stop.load()) {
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

                QVector<updater_util::DownloadRoute> routes =
                    updater_util::buildDownloadRoutes(job.url, job.mirrorMode);
                QVector<int> latencies(routes.size(), 99999);

                const quint64 reqId = job.reqId;
                if (job.mirrorMode.trimmed().toLower() == QLatin1String("auto") && routes.size() > 1 && !cancelDownload.load()) {
                    if (!stop.load()) {
                        emit owner->routeStatusChanged(reqId, QStringLiteral("正在测速优选最快下载线路…"));
                    }
                    std::vector<std::thread> probes;
                    probes.reserve(static_cast<size_t>(routes.size()));
                    for (int i = 0; i < routes.size(); ++i) {
                        const std::wstring wUrl = routes[i].url.toStdWString();
                        probes.emplace_back([&latencies, i, wUrl]() {
                            const win_http::ProbeResult pr = win_http::probeUrl(wUrl, 3200);
                            if (pr.ok) {
                                latencies[i] = pr.latencyMs;
                            }
                        });
                    }
                    for (auto& t : probes) {
                        if (t.joinable()) t.join();
                    }

                    QVector<int> order(routes.size());
                    for (int i = 0; i < routes.size(); ++i) order[i] = i;
                    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                        return latencies[a] < latencies[b];
                    });
                    QVector<updater_util::DownloadRoute> sortedRoutes;
                    QVector<int> sortedLat;
                    sortedRoutes.reserve(routes.size());
                    sortedLat.reserve(routes.size());
                    for (int idx : order) {
                        sortedRoutes.push_back(routes[idx]);
                        sortedLat.push_back(latencies[idx]);
                    }
                    routes = std::move(sortedRoutes);
                    latencies = std::move(sortedLat);
                }

                win_http::DownloadResult dl;
                QString lastError = QStringLiteral("所有下载线路均不可用");
                for (int i = 0; i < routes.size(); ++i) {
                    if (stop.load() || cancelDownload.load()) {
                        lastError = QStringLiteral("已取消下载");
                        break;
                    }
                    const auto& route = routes[i];
                    if (!stop.load()) {
                        const QString latTxt = (latencies[i] < 99999)
                            ? QStringLiteral(" (%1 ms)").arg(latencies[i])
                            : QString();
                        emit owner->routeStatusChanged(
                            reqId, QStringLiteral("正在使用：%1%2").arg(route.label, latTxt));
                    }

                    QFile::remove(destPath);
                    auto lastEmit = std::chrono::steady_clock::now();
                    dl = win_http::downloadToFile(
                        route.url.toStdWString(),
                        destPath.toStdWString(),
                        headers,
                        [this, reqId, &lastEmit](uint64_t received, uint64_t total) {
                            if (stop.load()) return;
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

                    if (cancelDownload.load() || QString::fromUtf8(dl.error.c_str()) == QLatin1String("已取消下载")) {
                        dl.ok = false;
                        lastError = QStringLiteral("已取消下载");
                        break;
                    }

                    if (dl.ok) {
                        QString validErr;
                        if (updater_util::validateDownloadedPayload(destPath, safeName, &validErr)) {
                            break;
                        }
                        dl.ok = false;
                        QFile::remove(destPath);
                        lastError = validErr;
                    } else {
                        lastError = QString::fromUtf8(dl.error.c_str());
                    }

                    if (i + 1 < routes.size() && !stop.load() && !cancelDownload.load()) {
                        emit owner->routeStatusChanged(reqId, QStringLiteral("线路不可用，正在切换下一加速线路…"));
                    }
                }

                if (!stop.load()) {
                    if (!dl.ok) {
                        update_installer::InstallResult failedRes;
                        failedRes.outcome = update_installer::InstallOutcome::Failed;
                        failedRes.message = lastError;
                        emit owner->updateApplied(job.reqId, failedRes);
                    } else {
                        emit owner->installStatusChanged(job.reqId, QStringLiteral("校验通过，正在准备自动替换并重启…"));
                        const update_installer::InstallResult res = update_installer::prepareAndApplyUpdate(
                            destPath,
                            safeName,
                            [this, reqId](const QString& statusText) {
                                if (!stop.load() && !statusText.isEmpty()) {
                                    emit owner->installStatusChanged(reqId, statusText);
                                }
                            });
                        if (!stop.load()) {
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

quint64 UpdateService::checkLatestAsync(const QString& mirrorMode) {
    const quint64 id = m_nextId.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->queue.push_back({Impl::JobKind::CheckLatest, id, {}, {}, mirrorMode});
    }
    m_impl->cv.notify_one();
    return id;
}

quint64 UpdateService::downloadAndInstallAsync(
    const QString& url,
    const QString& suggestedFilename,
    const QString& mirrorMode) {
    m_impl->cancelDownload.store(false);
    const quint64 id = m_nextId.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->queue.push_back({Impl::JobKind::DownloadAsset, id, url, suggestedFilename, mirrorMode});
    }
    m_impl->cv.notify_one();
    return id;
}

void UpdateService::cancelDownload() {
    m_impl->cancelDownload.store(true);
}
