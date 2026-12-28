#include "app/updater.h"

#include "platform/win_http.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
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
    return QStringLiteral("1.3.10");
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
    if (info.sha256Url.isEmpty()) {
#ifdef Q_OS_MACOS
        info.sha256Url = base + QStringLiteral("/SHA256SUMS.txt");
#else
        info.sha256Url = base + QLatin1Char('/') + info.assetName + QStringLiteral(".sha256");
#endif
    }
}

QString currentReleaseNotes() {
    return QStringLiteral(
        "WhitePin v1.3.10 更新内容：\n\n"
        "• 新增「对照翻译」显示方式（选区上方同排版译文）：保留原始选区完整可见，在上方浮空渲染等尺寸同排版译文（空间不足自动回退下方/左右/等比缩放）；设置页支持原位覆盖 / 对照翻译 / 独立弹窗三选一默认显示，截图主工具栏（下拉箭头/右键）、选区翻译工具条、OCR 工具栏与翻译弹窗均支持一键切换另外两种显示方式，且覆盖 ↔ 对照间瞬时切换零重复请求。\n"
        "• 新增「有道翻译（国内免费直连 · 免密钥）」引擎：无需代理与 API Key 即可高速直连（实测约 160–200ms），支持中与英/日/韩/法/俄/西/德互译及 HTML 实体安全解码；Google 免费翻译触发限流时优先自动降级至有道国内直连，再回退 MyMemory。\n"
        "• 截图翻译排版与字体统一加固：全面消除硬编码缺失字体（统一使用 theme::uiFontFamily()/monoFontFamily()），译文渲染按阅读顺序排序并新增已放置框防重叠保护、自动向下扩框防裁切与灰阶背景对比度优化，修复取消下载文案比较 bug。\n"
        "• 优化 macOS 首次截图卡顿：ScreenCaptureKit 内容缓存延长至 10 分钟并监听显示器拓扑变更失效、多屏并行截图、惰性创建隐藏工具栏/OCR/翻译条、将毛玻璃模糊移至后台线程并在启动后预热字体与常用图标（消除 162ms 字体别名扫描停顿）。\n"
        "• 新增回归测试 testDomesticFreeAndCompareTranslate（共 38 组离线 CTest 套件全部通过）。");
}

bool isTrustedGitHubUrl(const QString& url) {
    const QUrl parsed(url.trimmed());
    if (!parsed.isValid() || parsed.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const QString host = parsed.host().toLower();
    if (host == QLatin1String("github.com")) {
        return parsed.path().startsWith(QLatin1String("/Baicaioo1/WhitePin/"), Qt::CaseInsensitive);
    }
    return host == QLatin1String("objects.githubusercontent.com") ||
           host == QLatin1String("release-assets.githubusercontent.com");
}

QString normalizeSha256Hex(const QString& raw) {
    QString s = raw.trimmed().toLower();
    if (s.startsWith(QLatin1String("sha256:"))) {
        s = s.mid(7).trimmed();
    }
    if (s.size() != 64) {
        return {};
    }
    for (QChar ch : s) {
        const ushort u = ch.unicode();
        const bool isHex = (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f');
        if (!isHex) {
            return {};
        }
    }
    return s;
}

QString parseSha256Manifest(const QString& content, const QString& assetName) {
    const QString want = QFileInfo(QString(assetName).replace(QLatin1Char('\\'), QLatin1Char('/'))).fileName().toLower();
    const QStringList lines = content.split(QLatin1Char('\n'));
    static const QRegularExpression wsRe(QStringLiteral("\\s+"));
    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const QStringList fields = line.split(wsRe, Qt::SkipEmptyParts);
        if (fields.isEmpty()) {
            continue;
        }
        const QString sum = normalizeSha256Hex(fields[0]);
        if (sum.isEmpty()) {
            continue;
        }
        if (fields.size() == 1) {
            return sum;
        }
        QString entryName = fields[1];
        if (entryName.startsWith(QLatin1Char('*'))) {
            entryName.remove(0, 1);
        }
        const QString entryBase = QFileInfo(entryName.replace(QLatin1Char('\\'), QLatin1Char('/'))).fileName().toLower();
        if (want.isEmpty() || entryBase == want) {
            return sum;
        }
    }
    return {};
}

QString computeFileSha256(const QString& filePath, QString* errorOut) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("无法读取下载文件以计算 SHA-256");
        return {};
    }
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    QByteArray buf;
    buf.resize(64 * 1024);
    while (!f.atEnd()) {
        const qint64 n = f.read(buf.data(), buf.size());
        if (n < 0) {
            if (errorOut) *errorOut = QStringLiteral("读取下载文件失败");
            return {};
        }
        if (n > 0) {
            hasher.addData(QByteArrayView(buf.constData(), n));
        }
    }
    return QString::fromLatin1(hasher.result().toHex());
}

QVector<DownloadRoute> buildDownloadRoutes(
    const QString& canonicalUrl,
    const QString& mirrorMode,
    bool allowMirrors) {
    QVector<DownloadRoute> routes;
    const QString clean = canonicalUrl.trimmed();
    if (clean.isEmpty() || !isTrustedGitHubUrl(clean)) return routes;

    const QString mode = mirrorMode.trimmed().toLower();
    const DownloadRoute direct{QStringLiteral("直连 GitHub"), clean, false};

    // Never route unverified downloads through third-party mirrors.
    if (!allowMirrors || mode == QLatin1String("direct")) {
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
    qint64 minBytesOverride,
    const QString& expectedSha256) {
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

    const QString cleanExpected = expectedSha256.trimmed();
    if (!cleanExpected.isEmpty()) {
        const QString wantSha = normalizeSha256Hex(cleanExpected);
        if (wantSha.isEmpty()) {
            if (errorOut) *errorOut = QStringLiteral("官方 SHA-256 校验值格式无效");
            return false;
        }
        const QString actualSha = computeFileSha256(filePath, errorOut);
        if (actualSha.isEmpty()) {
            return false;
        }
        if (actualSha != wantSha) {
            if (errorOut) *errorOut = QStringLiteral("安装包 SHA-256 校验不匹配，已删除异常文件");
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
    QString fallbackSha;
    qint64 fallbackSize = 0;
    QString sumsUrl;
    QHash<QString, QString> shaAssetUrls;
    for (const QJsonValue& val : assets) {
        const QJsonObject a = val.toObject();
        const QString name = a.value(QStringLiteral("name")).toString().trimmed();
        const QString dl = a.value(QStringLiteral("browser_download_url")).toString().trimmed();
        const QString digest = normalizeSha256Hex(a.value(QStringLiteral("digest")).toString());
        const qint64 assetSz = static_cast<qint64>(a.value(QStringLiteral("size")).toDouble(0.0));
        if (name.isEmpty() || dl.isEmpty()) continue;
        const QString lowerName = name.toLower();
        if (lowerName == QLatin1String("sha256sums.txt")) {
            sumsUrl = dl;
            continue;
        }
        if (lowerName.endsWith(QLatin1String(".sha256"))) {
            shaAssetUrls.insert(lowerName, dl);
            continue;
        }
        if (info.downloadUrl.isEmpty() && name.endsWith(preferredExt, Qt::CaseInsensitive)) {
            info.assetName = name;
            info.downloadUrl = dl;
            info.assetSize = assetSz;
            info.expectedSha256 = digest;
        } else if (fallbackUrl.isEmpty() && name.endsWith(fallbackExt, Qt::CaseInsensitive)) {
            fallbackName = name;
            fallbackUrl = dl;
            fallbackSize = assetSz;
            fallbackSha = digest;
        }
    }
    if (info.downloadUrl.isEmpty() && !fallbackUrl.isEmpty()) {
        info.assetName = fallbackName;
        info.downloadUrl = fallbackUrl;
        info.assetSize = fallbackSize;
        info.expectedSha256 = fallbackSha;
    }
    if (!info.assetName.isEmpty()) {
        const QString specificKey = info.assetName.toLower() + QStringLiteral(".sha256");
        if (shaAssetUrls.contains(specificKey)) {
            info.sha256Url = shaAssetUrls.value(specificKey);
        } else if (!sumsUrl.isEmpty()) {
            info.sha256Url = sumsUrl;
        }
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
        QString expectedSha256;
        QString sha256Url;
        QString targetVersion;
        qint64 expectedSize = 0;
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

                if (info.error.isEmpty() && info.hasUpdate &&
                    info.assetName.endsWith(QLatin1String(".pkg"), Qt::CaseInsensitive)) {
                    update_installer::cleanupObsoleteCache(info.latestVersion, {}, false);
                    const QString cached = update_installer::findCachedPackage(
                        info.latestVersion,
                        info.assetName,
                        info.assetSize,
                        info.expectedSha256);
                    if (!cached.isEmpty()) {
                        info.cachedPackageSize = QFileInfo(cached).size();
                    }
                }

                if (!stop.load()) {
                    emit owner->checkFinished(job.reqId, info);
                }
            } else {
                QString safeName = QFileInfo(job.filename).fileName();
                if (safeName.isEmpty()) {
                    safeName = QStringLiteral("WhitePin_update.bin");
                }
#ifdef Q_OS_MACOS
                const bool usePkgCache = safeName.endsWith(QLatin1String(".pkg"), Qt::CaseInsensitive);
#else
                const bool usePkgCache = false;
#endif
                const QString dlDir = usePkgCache
                    ? update_installer::defaultUpdateCacheDir()
                    : update_installer::stagingDir();
                QDir().mkpath(dlDir);
                const QString destPath = QDir(dlDir).filePath(safeName);
                const QString partPath = destPath + QStringLiteral(".part");
                QString resolvedVersion = job.targetVersion.trimmed();
                if (resolvedVersion.isEmpty()) {
                    resolvedVersion = update_installer::packageVersionFromFilename(safeName);
                }

                const QString curr = updater_util::currentVersion();
                const std::vector<std::pair<std::wstring, std::wstring>> headers = {
                    {L"User-Agent", (QStringLiteral("WhitePin/") + curr).toStdWString()},
                    {L"Accept", L"application/octet-stream"},
                };

                const quint64 reqId = job.reqId;
                if (!updater_util::isTrustedGitHubUrl(job.url)) {
                    if (!stop.load()) {
                        update_installer::InstallResult failedRes;
                        failedRes.outcome = update_installer::InstallOutcome::Failed;
                        failedRes.message = QStringLiteral("更新下载地址不受信任，已中止下载");
                        emit owner->updateApplied(reqId, failedRes);
                    }
                    continue;
                }

                // Only fetch checksum manifests directly from trusted official GitHub URLs.
                QString expectedSha = updater_util::normalizeSha256Hex(job.expectedSha256);
                if (expectedSha.isEmpty()) {
                    QStringList shaCandidates;
                    if (!job.sha256Url.trimmed().isEmpty()) {
                        shaCandidates.push_back(job.sha256Url.trimmed());
                    }
                    shaCandidates.push_back(job.url.trimmed() + QStringLiteral(".sha256"));
                    const int lastSlash = job.url.lastIndexOf(QLatin1Char('/'));
                    if (lastSlash > 0) {
                        shaCandidates.push_back(job.url.left(lastSlash + 1) + QStringLiteral("SHA256SUMS.txt"));
                    }
                    for (const QString& candUrl : shaCandidates) {
                        if (stop.load() || cancelDownload.load()) break;
                        if (!updater_util::isTrustedGitHubUrl(candUrl)) continue;
                        const win_http::HttpResponse sumResp = win_http::get(candUrl.toStdWString(), headers, 8000);
                        if (sumResp.error.empty() && sumResp.statusCode >= 200 && sumResp.statusCode < 300) {
                            const QString body = QString::fromUtf8(sumResp.body.data(), static_cast<int>(sumResp.body.size()));
                            const QString parsedSum = updater_util::parseSha256Manifest(body, safeName);
                            if (!parsedSum.isEmpty()) {
                                expectedSha = parsedSum;
                                break;
                            }
                        }
                    }
                }

                bool reusedCache = false;
                if (usePkgCache && !resolvedVersion.isEmpty() && !cancelDownload.load()) {
                    if (!stop.load()) {
                        emit owner->routeStatusChanged(reqId, QStringLiteral("正在校验本地缓存安装包…"));
                    }
                    update_installer::cleanupObsoleteCache(resolvedVersion, {}, false, dlDir);
                    const QString cachedPath = update_installer::findCachedPackage(
                        resolvedVersion, safeName, job.expectedSize, expectedSha, dlDir);
                    if (!cachedPath.isEmpty()) {
                        reusedCache = true;
                        if (!stop.load()) {
                            emit owner->installStatusChanged(reqId, QStringLiteral("已命中本地缓存安装包，正在校验…"));
                        }
                    }
                }

                win_http::DownloadResult dl;
                QString lastError = QStringLiteral("所有下载线路均不可用");
                if (reusedCache) {
                    dl.ok = true;
                } else {
                    const bool allowMirrors = !expectedSha.isEmpty();
                    QVector<updater_util::DownloadRoute> routes =
                        updater_util::buildDownloadRoutes(job.url, job.mirrorMode, allowMirrors);
                    if (!allowMirrors && !stop.load() && job.mirrorMode.trimmed().toLower() != QLatin1String("direct")) {
                        emit owner->routeStatusChanged(reqId, QStringLiteral("未获取到官方 SHA-256，已禁用加速镜像并切换为 GitHub 直连…"));
                    }
                    QVector<int> latencies(routes.size(), 99999);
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

                    const QString writePath = usePkgCache ? partPath : destPath;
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

                        QFile::remove(writePath);
                        auto lastEmit = std::chrono::steady_clock::now();
                        dl = win_http::downloadToFile(
                            route.url.toStdWString(),
                            writePath.toStdWString(),
                            headers,
                            [this, reqId, lastEmit](uint64_t received, uint64_t total) mutable {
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

                        if (cancelDownload.load() || QString::fromUtf8(dl.error.c_str()) == QStringLiteral("已取消下载")) {
                            dl.ok = false;
                            QFile::remove(writePath);
                            lastError = QStringLiteral("已取消下载");
                            break;
                        }

                        if (dl.ok) {
                            QString validErr;
                            const qint64 actualSize = QFileInfo(writePath).size();
                            const bool sizeMatches = (job.expectedSize <= 0) || (actualSize == job.expectedSize);
                            if (!sizeMatches) {
                                dl.ok = false;
                                QFile::remove(writePath);
                                lastError = QStringLiteral("安装包体积不匹配（期望 %1 字节，实际 %2 字节）")
                                                .arg(job.expectedSize)
                                                .arg(actualSize);
                            } else if (updater_util::validateDownloadedPayload(writePath, safeName, &validErr, -1, expectedSha)) {
                                if (usePkgCache) {
                                    const QString actualSha = updater_util::computeFileSha256(writePath, &validErr);
                                    if (actualSha.isEmpty() || !update_installer::atomicRenameFile(partPath, destPath)) {
                                        dl.ok = false;
                                        QFile::remove(partPath);
                                        lastError = validErr.isEmpty()
                                            ? QStringLiteral("写入本地安装包缓存失败")
                                            : validErr;
                                    } else {
                                        if (!resolvedVersion.isEmpty()) {
                                            update_installer::writeCacheMeta(
                                                update_installer::CacheMeta{resolvedVersion, safeName, actualSize, actualSha},
                                                dlDir);
                                        }
                                        break;
                                    }
                                } else {
                                    break;
                                }
                            } else {
                                dl.ok = false;
                                QFile::remove(writePath);
                                lastError = validErr;
                            }
                        } else {
                            QFile::remove(writePath);
                            lastError = QString::fromUtf8(dl.error.c_str());
                        }

                        if (i + 1 < routes.size() && !stop.load() && !cancelDownload.load()) {
                            emit owner->routeStatusChanged(reqId, QStringLiteral("线路不可用，正在切换下一加速线路…"));
                        }
                    }
                }

                if (!stop.load()) {
                    if (!dl.ok) {
                        update_installer::InstallResult failedRes;
                        failedRes.outcome = update_installer::InstallOutcome::Failed;
                        failedRes.message = lastError;
                        emit owner->updateApplied(job.reqId, failedRes);
                    } else {
                        if (!reusedCache) {
                            emit owner->installStatusChanged(
                                job.reqId,
                                usePkgCache
                                    ? QStringLiteral("校验通过，正在移除隔离属性并拉起系统安装器…")
                                    : QStringLiteral("校验通过，正在准备自动替换并重启…"));
                        }
                        const update_installer::InstallResult res = update_installer::prepareAndApplyUpdate(
                            destPath,
                            safeName,
                            [this, reqId](const QString& statusText) {
                                if (!stop.load() && !statusText.isEmpty()) {
                                    emit owner->installStatusChanged(reqId, statusText);
                                }
                            },
                            resolvedVersion);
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
    const QString& mirrorMode,
    const QString& expectedSha256,
    const QString& sha256Url,
    const QString& targetVersion,
    qint64 expectedSize) {
    m_impl->cancelDownload.store(false);
    const quint64 id = m_nextId.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->queue.push_back({
            Impl::JobKind::DownloadAsset,
            id,
            url,
            suggestedFilename,
            mirrorMode,
            expectedSha256,
            sha256Url,
            targetVersion,
            expectedSize});
    }
    m_impl->cv.notify_one();
    return id;
}

void UpdateService::cancelDownload() {
    m_impl->cancelDownload.store(true);
}
