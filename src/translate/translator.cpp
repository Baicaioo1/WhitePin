#include "translate/translator.h"

#include "platform/win_http.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

TranslateConfig TranslateConfig::fromSettings(const AppSettings& s) {
    TranslateConfig cfg;
    cfg.provider = s.translateProvider;
    cfg.serviceName = s.translateServiceName;
    cfg.apiUrl = s.translateApiUrl;
    cfg.apiKey = s.translateApiKey;
    cfg.model = s.translateModel;
    cfg.appId = s.translateAppId;
    cfg.targetLang = s.translateTargetLang;
    cfg.temperature = std::clamp(s.translateTemperature, 0.0, 2.0);
    cfg.topP = std::clamp(s.translateTopP, 0.0, 1.0);
    cfg.maxTokens = std::clamp(s.translateMaxTokens, 0, 65536);
    cfg.thinkingLevel = s.translateThinkingLevel.trimmed().toLower();
    cfg.timeoutSec = std::clamp(s.translateTimeoutSec, 5, 120);
    cfg.maxRps = std::clamp(s.translateMaxRps, 1, 60);
    cfg.promptPreset = s.translatePromptPreset;
    cfg.systemPrompt = s.translateSystemPrompt;
    cfg.userPrompt = s.translateUserPrompt;
    cfg.customPrompt = s.translateCustomPrompt;
    cfg.extraBody = s.translateExtraBody;
    cfg.extraHeaders = s.translateExtraHeaders;
    cfg.customBody = s.translateCustomBody;
    cfg.customResultPath = s.translateCustomResultPath;
    cfg.customAuthHeader = s.translateCustomAuthHeader;
    return cfg;
}

namespace translator_util {
namespace {

QString mapDeepLTarget(const QString& code) {
    if (code == QLatin1String("zh-CN")) return QStringLiteral("ZH-HANS");
    if (code == QLatin1String("zh-TW")) return QStringLiteral("ZH-HANT");
    if (code == QLatin1String("en")) return QStringLiteral("EN");
    if (code == QLatin1String("ja")) return QStringLiteral("JA");
    if (code == QLatin1String("ko")) return QStringLiteral("KO");
    if (code == QLatin1String("fr")) return QStringLiteral("FR");
    if (code == QLatin1String("de")) return QStringLiteral("DE");
    if (code == QLatin1String("es")) return QStringLiteral("ES");
    if (code == QLatin1String("ru")) return QStringLiteral("RU");
    return code.toUpper();
}

QString mapBingTarget(const QString& code) {
    if (code == QLatin1String("zh-CN")) return QStringLiteral("zh-Hans");
    if (code == QLatin1String("zh-TW")) return QStringLiteral("zh-Hant");
    return code;
}

QString mapQwenMtTarget(const QString& code) {
    if (code == QLatin1String("zh-CN")) return QStringLiteral("Chinese");
    if (code == QLatin1String("zh-TW")) return QStringLiteral("Traditional Chinese");
    if (code == QLatin1String("en")) return QStringLiteral("English");
    if (code == QLatin1String("ja")) return QStringLiteral("Japanese");
    if (code == QLatin1String("ko")) return QStringLiteral("Korean");
    if (code == QLatin1String("fr")) return QStringLiteral("French");
    if (code == QLatin1String("de")) return QStringLiteral("German");
    if (code == QLatin1String("es")) return QStringLiteral("Spanish");
    if (code == QLatin1String("ru")) return QStringLiteral("Russian");
    return code;
}

QString mapBaiduTarget(const QString& code) {
    if (code == QLatin1String("zh-CN")) return QStringLiteral("zh");
    if (code == QLatin1String("zh-TW")) return QStringLiteral("cht");
    if (code == QLatin1String("en")) return QStringLiteral("en");
    if (code == QLatin1String("ja")) return QStringLiteral("jp");
    if (code == QLatin1String("ko")) return QStringLiteral("kor");
    if (code == QLatin1String("fr")) return QStringLiteral("fra");
    if (code == QLatin1String("de")) return QStringLiteral("de");
    if (code == QLatin1String("es")) return QStringLiteral("spa");
    if (code == QLatin1String("ru")) return QStringLiteral("ru");
    return code.toLower();
}

QString mapGoogleTarget(const QString& code) {
    if (code == QLatin1String("zh-CN")) return QStringLiteral("zh-CN");
    if (code == QLatin1String("zh-TW")) return QStringLiteral("zh-TW");
    return code;
}

QString mapMyMemoryTarget(const QString& code) {
    if (code == QLatin1String("zh-CN")) return QStringLiteral("zh-CN");
    if (code == QLatin1String("zh-TW")) return QStringLiteral("zh-TW");
    if (code == QLatin1String("en")) return QStringLiteral("en");
    if (code == QLatin1String("ja")) return QStringLiteral("ja");
    if (code == QLatin1String("ko")) return QStringLiteral("ko");
    if (code == QLatin1String("fr")) return QStringLiteral("fr");
    if (code == QLatin1String("de")) return QStringLiteral("de");
    if (code == QLatin1String("es")) return QStringLiteral("es");
    if (code == QLatin1String("ru")) return QStringLiteral("ru");
    return code;
}

bool containsCjkCharacters(const QString& text) {
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        if ((u >= 0x4E00 && u <= 0x9FFF) ||
            (u >= 0x3400 && u <= 0x4DBF) ||
            (u >= 0xF900 && u <= 0xFAFF)) {
            return true;
        }
    }
    return false;
}

void appendSplitLongLine(QStringList& out, const QString& line, int maxUtf8Bytes) {
    QString current;
    int currentBytes = 0;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        const int chBytes = QString(ch).toUtf8().size();
        if (!current.isEmpty() && currentBytes + chBytes > maxUtf8Bytes) {
            const int lastSpace = current.lastIndexOf(QLatin1Char(' '));
            if (lastSpace > current.size() / 2) {
                const QString head = current.left(lastSpace).trimmed();
                const QString tail = current.mid(lastSpace + 1);
                if (!head.isEmpty()) out.push_back(head);
                current = tail;
                currentBytes = current.toUtf8().size();
            } else {
                out.push_back(current);
                current.clear();
                currentBytes = 0;
            }
        }
        current.append(ch);
        currentBytes += chBytes;
    }
    if (!current.isEmpty()) {
        out.push_back(current);
    }
}

bool looksLikeHtmlResponse(const QByteArray& rawBody) {
    const QByteArray head = rawBody.left(256).trimmed().toLower();
    return head.startsWith("<!doctype") || head.startsWith("<html") || head.contains("<html");
}

QString jsonQuotedString(const QString& text) {
    const QByteArray arrBytes = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    QString s = QString::fromUtf8(arrBytes);
    if (s.size() >= 2 && s.startsWith(QLatin1Char('[')) && s.endsWith(QLatin1Char(']'))) {
        return s.mid(1, s.size() - 2);
    }
    return QStringLiteral("\"\"");
}

QString valueToString(const QJsonValue& v) {
    if (v.isString()) return v.toString();
    if (v.isDouble()) return QString::number(v.toDouble());
    if (v.isBool()) return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    return {};
}

QJsonObject mergeJsonObjects(QJsonObject base, const QJsonObject& overlay) {
    for (auto it = overlay.constBegin(); it != overlay.constEnd(); ++it) {
        const QString& key = it.key();
        const QJsonValue& val = it.value();
        if (val.isObject() && base.value(key).isObject()) {
            base[key] = mergeJsonObjects(base.value(key).toObject(), val.toObject());
        } else {
            base[key] = val;
        }
    }
    return base;
}

bool applyExtraBodyJson(QJsonObject& payload, const QString& extraBodyText, QString* errOut) {
    const QString trimmed = extraBodyText.trimmed();
    if (trimmed.isEmpty()) return true;
    QJsonParseError jerr{};
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed.toUtf8(), &jerr);
    if (jerr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) {
            *errOut = QStringLiteral("请求体 Extra Body 必须是有效 JSON 对象：%1")
                          .arg(jerr.error == QJsonParseError::NoError ? QStringLiteral("根节点需为 {}") : jerr.errorString());
        }
        return false;
    }
    payload = mergeJsonObjects(payload, doc.object());
    return true;
}

void upsertHeader(QVector<QPair<QString, QString>>& headers, const QString& key, const QString& val) {
    for (auto& kv : headers) {
        if (kv.first.compare(key, Qt::CaseInsensitive) == 0) {
            kv.second = val;
            return;
        }
    }
    headers.push_back({key, val});
}

void applyHeaderLines(
    QVector<QPair<QString, QString>>& headers,
    const QString& headerBlock,
    const TranslateConfig& cfg) {
    const QStringList lines = headerBlock.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (QString line : lines) {
        line.replace(QStringLiteral("{{key}}"), cfg.apiKey.trimmed());
        line.replace(QStringLiteral("{{appid}}"), cfg.appId.trimmed());
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            const QString k = line.left(colon).trimmed();
            const QString v = line.mid(colon + 1).trimmed();
            if (!k.isEmpty() && !v.isEmpty()) {
                upsertHeader(headers, k, v);
            }
        }
    }
}

QString expandPromptPlaceholders(QString tpl, const QString& targetLang, const QString& targetName) {
    tpl.replace(QStringLiteral("{{to}}"), targetName);
    tpl.replace(QStringLiteral("{{target_name}}"), targetName);
    tpl.replace(QStringLiteral("{{target}}"), targetLang);
    return tpl;
}

QString completeBaseUrl(const QString& provider, QString url) {
    url = url.trimmed();
    if (url.isEmpty()) return url;

    const QUrl parsed(url);
    const QString path = parsed.path();

    if (provider == QLatin1String("gemini")) {
        while (url.endsWith(QLatin1Char('/'))) url.chop(1);
        if (url.endsWith(QLatin1String("/v1beta"), Qt::CaseInsensitive) ||
            url.endsWith(QLatin1String("/v1"), Qt::CaseInsensitive)) {
            url += QStringLiteral("/models/{{model}}:generateContent");
        }
        return url;
    }

    if (provider == QLatin1String("claude")) {
        if (!url.contains(QStringLiteral("/messages"), Qt::CaseInsensitive)) {
            while (url.endsWith(QLatin1Char('/'))) url.chop(1);
            if (url.endsWith(QStringLiteral("/v1"), Qt::CaseInsensitive)) {
                url += QStringLiteral("/messages");
            } else if (path.isEmpty() || path == QLatin1String("/")) {
                url += QStringLiteral("/v1/messages");
            }
        }
        return url;
    }

    if (isOpenAiStyleProvider(provider)) {
        if (!url.contains(QStringLiteral("/chat/completions"), Qt::CaseInsensitive)) {
            while (url.endsWith(QLatin1Char('/'))) url.chop(1);
            if (url.endsWith(QStringLiteral("/v1"), Qt::CaseInsensitive) ||
                url.endsWith(QStringLiteral("/v4"), Qt::CaseInsensitive)) {
                url += QStringLiteral("/chat/completions");
            } else if (path.isEmpty() || path == QLatin1String("/")) {
                url += QStringLiteral("/v1/chat/completions");
            }
        }
    }
    return url;
}

}  // namespace

QVector<TranslateProviderPreset> providerPresets() {
    return {
        {QStringLiteral("google_free"),
         QStringLiteral("Google 翻译（免费免密钥）"),
         QStringLiteral("https://translate.googleapis.com/translate_a/single"),
         {},
         false, false, false, false, false, false,
         QStringLiteral("免密钥直接调用 Google GTX 翻译；自动继承系统代理，遇到共享代理 IP 触发 HTTP 429 限流时自动降级到有道国内直连或 MyMemory 公开 JSON 接口。")},
        {QStringLiteral("youdao_free"),
         QStringLiteral("有道翻译（国内免费直连 · 免密钥）"),
         QStringLiteral("https://m.youdao.com/translate"),
         {},
         false, false, false, false, false, false,
         QStringLiteral("国内免代理直连有道移动翻译（无需 API Key，响应快）；支持英/日/韩/法/俄/西/德与中文互译，非中文语种间互译或临时异常时自动降级至 MyMemory 公开 JSON 接口。")},
        {QStringLiteral("azure_translator"),
         QStringLiteral("微软 Azure 翻译（官方 API · 含免费额度）"),
         QStringLiteral("https://api.cognitive.microsofttranslator.com/translate"),
         {},
         true, true, false, false, true, false,
         QStringLiteral("原 Edge 免费端点已失效下线；现接入微软官方 Azure Translator API v3（F0 免费版每月 200 万字符，全局资源区域可留空）。")},
        {QStringLiteral("gemini"),
         QStringLiteral("Google Gemini (AI Studio 官方 API)"),
         QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models/{{model}}:generateContent"),
         {QStringLiteral("gemini-3.8-flash"), QStringLiteral("gemini-3.5-flash-lite"), QStringLiteral("gemini-4-hydrogen"), QStringLiteral("gemini-4-neon"), QStringLiteral("gemini-3-flash-preview"), QStringLiteral("gemini-2.5-flash")},
         true, true, true, true, false, false,
         QStringLiteral("填写 Google AI Studio API Key；支持 Base URL（如 /v1beta）自动补全与 {{model}} 占位符，可勾选“自定义”输入任意模型。")},
        {QStringLiteral("openai"),
         QStringLiteral("OpenAI (官方 Chat Completions API)"),
         QStringLiteral("https://api.openai.com/v1/chat/completions"),
         {QStringLiteral("gpt-4.1-mini"), QStringLiteral("gpt-4.1-nano"), QStringLiteral("gpt-4o-mini"), QStringLiteral("gpt-5-mini"), QStringLiteral("gpt-4.1"), QStringLiteral("o4-mini")},
         true, true, true, true, false, false,
         QStringLiteral("官方 OpenAI Chat Completions 接口，支持只填 Base URL（自动补全 /chat/completions）；o 系列与 gpt-5 自动适配 max_completion_tokens。")},
        {QStringLiteral("deepseek"),
         QStringLiteral("DeepSeek 深度求索"),
         QStringLiteral("https://api.deepseek.com/v1/chat/completions"),
         {QStringLiteral("deepseek-chat"), QStringLiteral("deepseek-reasoner")},
         true, true, true, true, false, false,
         QStringLiteral("国内低延迟高性价比官方翻译引擎，推荐 deepseek-chat（deepseek-reasoner 自动禁用不支持的采样参数）。")},
        {QStringLiteral("claude"),
         QStringLiteral("Anthropic Claude (官方 Messages API)"),
         QStringLiteral("https://api.anthropic.com/v1/messages"),
         {QStringLiteral("claude-haiku-4-5"), QStringLiteral("claude-sonnet-4-6"), QStringLiteral("claude-sonnet-4-5"), QStringLiteral("claude-sonnet-4-20250514")},
         true, true, true, true, false, false,
         QStringLiteral("使用 Anthropic Messages 官方接口（自动遵循 Claude 4.5+ 单采样参数及 Thinking 预算约束）。")},
        {QStringLiteral("siliconflow"),
         QStringLiteral("硅基流动 (SiliconFlow)"),
         QStringLiteral("https://api.siliconflow.cn/v1/chat/completions"),
         {QStringLiteral("Qwen/Qwen2.5-7B-Instruct"), QStringLiteral("Qwen/Qwen3-32B"), QStringLiteral("deepseek-ai/DeepSeek-V3"), QStringLiteral("THUDM/glm-4-9b-chat")},
         true, true, true, true, false, false,
         QStringLiteral("国内多模型聚合平台，填入 SiliconFlow API Key 即可使用。")},
        {QStringLiteral("qwen"),
         QStringLiteral("阿里通义千问 (DashScope)"),
         QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions"),
         {QStringLiteral("qwen-plus"), QStringLiteral("qwen-mt-turbo"), QStringLiteral("qwen-mt-plus"), QStringLiteral("qwen-turbo"), QStringLiteral("qwen-max")},
         true, true, true, true, false, false,
         QStringLiteral("阿里云百炼兼容模式官方接口；选用 qwen-mt-* 专用翻译模型时自动启用 translation_options 官方协议。")},
        {QStringLiteral("zhipu"),
         QStringLiteral("智谱清言 (GLM)"),
         QStringLiteral("https://open.bigmodel.cn/api/paas/v4/chat/completions"),
         {QStringLiteral("glm-4.7-flash"), QStringLiteral("glm-4.5-flash"), QStringLiteral("glm-4-flash"), QStringLiteral("glm-4-air"), QStringLiteral("glm-4-plus")},
         true, true, true, true, false, false,
         QStringLiteral("智谱开放平台官方 API，支持 glm-4.7-flash / glm-4.5-flash / glm-4-flash 等免费或高性能层级。")},
        {QStringLiteral("openrouter"),
         QStringLiteral("OpenRouter"),
         QStringLiteral("https://openrouter.ai/api/v1/chat/completions"),
         {QStringLiteral("google/gemini-3.8-flash"), QStringLiteral("google/gemini-3.5-flash-lite"), QStringLiteral("openai/gpt-4.1-mini"), QStringLiteral("openai/gpt-5-mini"), QStringLiteral("anthropic/claude-haiku-4.5"), QStringLiteral("anthropic/claude-sonnet-4.6"), QStringLiteral("deepseek/deepseek-v3.2")},
         true, true, true, true, false, false,
         QStringLiteral("一站式聚合官方路由；支持只填 Base URL（如 https://openrouter.ai/api/v1）。")},
        {QStringLiteral("ollama"),
         QStringLiteral("本地 Ollama（完全离线 · 免密钥）"),
         QStringLiteral("http://127.0.0.1:11434/v1/chat/completions"),
         {QStringLiteral("qwen2.5:7b"), QStringLiteral("llama3.1:8b"), QStringLiteral("gemma3:12b")},
         false, true, true, true, false, false,
         QStringLiteral("连接本地运行的 Ollama OpenAI 兼容服务（API Key 留空即可）。")},
        {QStringLiteral("openai_compat"),
         QStringLiteral("通用 OpenAI 兼容接口（自建/OneAPI）"),
         QStringLiteral("https://api.openai.com/v1/chat/completions"),
         {QStringLiteral("gpt-4o-mini"), QStringLiteral("deepseek-chat"), QStringLiteral("qwen-plus")},
         true, true, true, true, false, false,
         QStringLiteral("适配 OneAPI / NewAPI / LM Studio / vLLM 等所有 OpenAI 兼容接口。")},
        {QStringLiteral("deepl"),
         QStringLiteral("DeepL 官方翻译 API"),
         QStringLiteral("https://api-free.deepl.com/v2/translate"),
         {},
         true, true, false, false, false, false,
         QStringLiteral("Pro 版请将地址修改为 https://api.deepl.com/v2/translate。")},
        {QStringLiteral("deeplx"),
         QStringLiteral("DeepLX（免费/自建接口）"),
         QStringLiteral("http://127.0.0.1:1188/translate"),
         {},
         false, true, false, false, false, false,
         QStringLiteral("填写本地或公网 DeepLX 接口地址（若服务端启用 Token，可填入 API Key）。")},
        {QStringLiteral("baidu"),
         QStringLiteral("百度通用翻译 API"),
         QStringLiteral("https://fanyi-api.baidu.com/api/trans/vip/translate"),
         {},
         true, true, false, false, true, false,
         QStringLiteral("填入百度翻译开放平台的 APP ID 与密钥，自动生成 MD5 签名请求。")},
        {QStringLiteral("custom_json"),
         QStringLiteral("自定义 HTTP JSON 模板"),
         QString(),
         {},
         false, true, true, true, false, true,
         QStringLiteral("支持自由配置请求头 ({{key}})、JSON 请求体 ({{text_json}}, {{target}}) 与结果提取路径。")},
    };
}

const TranslateProviderPreset* findProviderPreset(const QString& id) {
    static const QVector<TranslateProviderPreset> kPresets = providerPresets();
    for (const auto& p : kPresets) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

bool isOpenAiStyleProvider(const QString& id) {
    return id == QLatin1String("openai") ||
           id == QLatin1String("deepseek") ||
           id == QLatin1String("siliconflow") ||
           id == QLatin1String("qwen") ||
           id == QLatin1String("zhipu") ||
           id == QLatin1String("openrouter") ||
           id == QLatin1String("ollama") ||
           id == QLatin1String("openai_compat");
}

bool isLlmProvider(const QString& id) {
    return id == QLatin1String("gemini") || id == QLatin1String("claude") || isOpenAiStyleProvider(id);
}

QVector<QPair<QString, QString>> promptPresets() {
    return {
        {QStringLiteral("general"), QStringLiteral("通用专家（标准精准直译）")},
        {QStringLiteral("academic"), QStringLiteral("学术论文专家")},
        {QStringLiteral("tech"), QStringLiteral("代码与技术文档专家")},
        {QStringLiteral("concise"), QStringLiteral("UI / 贴图紧凑直译")},
        {QStringLiteral("ui_game"), QStringLiteral("软件界面 / 游戏本地化")},
        {QStringLiteral("finance_legal"), QStringLiteral("金融与法律契约专家")},
        {QStringLiteral("custom"), QStringLiteral("自定义系统提示词")},
    };
}

QString defaultSystemPromptForPreset(const QString& presetId) {
    if (presetId == QLatin1String("academic")) {
        return QStringLiteral(
            "You are a professional {{to}} academic translator. Translate each source item accurately using formal scholarly terminology into {{to}}.\n\n"
            "## Requirements\n"
            "- Preserve formulas, citations, line breaks, and numbering markers (such as [[[0]]]).\n"
            "- Output ONLY the translated text without explanations or markdown wrappers.");
    }
    if (presetId == QLatin1String("tech")) {
        return QStringLiteral(
            "You are a senior software engineering translator. Translate each item clearly and naturally into {{to}}.\n\n"
            "## Requirements\n"
            "- Keep code identifiers, CLI flags, API names, placeholders, and numbering markers intact.\n"
            "- Output ONLY the translated text without commentary.");
    }
    if (presetId == QLatin1String("concise")) {
        return QStringLiteral(
            "Translate concisely and accurately into {{to}} so the text fits compactly inside the original UI bounds. "
            "Preserve line breaks and numbering markers intact. Output ONLY the translated text.");
    }
    if (presetId == QLatin1String("ui_game")) {
        return QStringLiteral(
            "You are an expert UI and game localization translator for {{to}}. Render menus, labels, and tooltips naturally and idiomatically in {{to}}. "
            "Keep placeholders and numbering markers intact. Output ONLY the translated text.");
    }
    if (presetId == QLatin1String("finance_legal")) {
        return QStringLiteral(
            "You are a professional {{to}} financial and legal translator. Translate strictly and unambiguously into {{to}} using standard legal/financial phrasing. "
            "Preserve numbers, clauses, and numbering markers intact. Output ONLY the translated text.");
    }
    return QStringLiteral(
        "You are a professional {{to}} native translator. Translate each source item accurately and fluently into {{to}}.\n\n"
        "## Translation Requirements\n"
        "- Treat each source item as a complete translation unit, including a single word, short phrase, heading, or label.\n"
        "- Return only the translated content, preserving meaning, tone, line breaks, and numbering markers (such as [[[0]]]). Do not add explanations.\n"
        "- Keep code, URLs, placeholders, and tokens that should remain untranslated unchanged.");
}

QString defaultUserPromptTemplate() {
    return QStringLiteral("Translate to {{to}}:\n\n{{text}}");
}

QString defaultExtraBodyTemplate(const QString& providerId, const QString& model) {
    if (providerId == QLatin1String("gemini")) {
        if (model.contains(QLatin1String("gemini-2.5"), Qt::CaseInsensitive) ||
            model.contains(QLatin1String("gemini-2.0"), Qt::CaseInsensitive)) {
            return QStringLiteral("{\n  \"generationConfig\": {\n    \"maxOutputTokens\": 4096,\n    \"thinkingConfig\": {\n      \"thinkingBudget\": 1024\n    }\n  }\n}");
        }
        return QStringLiteral("{\n  \"generationConfig\": {\n    \"maxOutputTokens\": 4096,\n    \"thinkingConfig\": {\n      \"thinkingLevel\": \"low\"\n    }\n  }\n}");
    }
    if (providerId == QLatin1String("claude")) {
        return QStringLiteral("{\n  \"max_tokens\": 4096\n}");
    }
    return QStringLiteral("{\n  \"max_tokens\": 4096,\n  \"top_p\": 1.0\n}");
}

QString resolvedSystemPrompt(const TranslateConfig& cfg, const QString& targetLang) {
    const QString langName = targetLanguageName(targetLang);
    if (!cfg.systemPrompt.trimmed().isEmpty()) {
        return expandPromptPlaceholders(cfg.systemPrompt.trimmed(), targetLang, langName);
    }
    if (cfg.promptPreset == QLatin1String("custom") && !cfg.customPrompt.trimmed().isEmpty()) {
        return expandPromptPlaceholders(cfg.customPrompt.trimmed(), targetLang, langName);
    }
    return expandPromptPlaceholders(defaultSystemPromptForPreset(cfg.promptPreset), targetLang, langName);
}

QString resolvedUserPrompt(const TranslateConfig& cfg, const QString& text, const QString& targetLang) {
    const QString tpl = cfg.userPrompt.trimmed();
    if (tpl.isEmpty()) return text;
    const QString langName = targetLanguageName(targetLang);
    QString out = expandPromptPlaceholders(tpl, targetLang, langName);
    if (out.contains(QStringLiteral("{{text}}"))) {
        out.replace(QStringLiteral("{{text}}"), text);
    } else {
        out += QStringLiteral("\n\n") + text;
    }
    return out;
}

QString targetLanguageName(const QString& code) {
    if (code == QLatin1String("zh-CN")) return QStringLiteral("Simplified Chinese (简体中文)");
    if (code == QLatin1String("zh-TW")) return QStringLiteral("Traditional Chinese (繁體中文)");
    if (code == QLatin1String("en")) return QStringLiteral("English");
    if (code == QLatin1String("ja")) return QStringLiteral("Japanese");
    if (code == QLatin1String("ko")) return QStringLiteral("Korean");
    if (code == QLatin1String("fr")) return QStringLiteral("French");
    if (code == QLatin1String("de")) return QStringLiteral("German");
    if (code == QLatin1String("es")) return QStringLiteral("Spanish");
    if (code == QLatin1String("ru")) return QStringLiteral("Russian");
    return code;
}

QVector<QPair<QString, QString>> supportedTargetLanguages() {
    return {
        {QStringLiteral("zh-CN"), QStringLiteral("简体中文")},
        {QStringLiteral("zh-TW"), QStringLiteral("繁体中文")},
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("ja"), QStringLiteral("日本語")},
        {QStringLiteral("ko"), QStringLiteral("한국어")},
        {QStringLiteral("fr"), QStringLiteral("Français")},
        {QStringLiteral("de"), QStringLiteral("Deutsch")},
        {QStringLiteral("es"), QStringLiteral("Español")},
        {QStringLiteral("ru"), QStringLiteral("Русский")},
    };
}

QString extractJsonPath(const QJsonValue& root, const QString& dotPath) {
    QString normalized = dotPath.trimmed();
    if (normalized.isEmpty()) return {};
    normalized.replace(QRegularExpression(QStringLiteral(R"(\[(\d+)\])")), QStringLiteral(".\\1"));
    const QStringList parts = normalized.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    QJsonValue cur = root;
    for (const QString& part : parts) {
        if (cur.isObject()) {
            cur = cur.toObject().value(part);
        } else if (cur.isArray()) {
            bool ok = false;
            const int idx = part.toInt(&ok);
            const QJsonArray arr = cur.toArray();
            if (!ok || idx < 0 || idx >= arr.size()) {
                return {};
            }
            cur = arr.at(idx);
        } else {
            return {};
        }
        if (cur.isUndefined() || cur.isNull()) {
            return {};
        }
    }
    return valueToString(cur);
}

QString mapYoudaoMobileType(const QString& text, const QString& targetLang) {
    const QString tgt = targetLang.trimmed().toLower();
    if (tgt.startsWith(QLatin1String("zh"))) {
        return QStringLiteral("AUTO");
    }
    const bool hasCjk = containsCjkCharacters(text);
    if (tgt == QLatin1String("en")) {
        return hasCjk ? QStringLiteral("ZH_CN2EN") : QStringLiteral("AUTO");
    }
    if (!hasCjk) {
        return {};
    }
    if (tgt == QLatin1String("ja")) return QStringLiteral("ZH_CN2JA");
    if (tgt == QLatin1String("ko")) return QStringLiteral("ZH_CN2KR");
    if (tgt == QLatin1String("fr")) return QStringLiteral("ZH_CN2FR");
    if (tgt == QLatin1String("ru")) return QStringLiteral("ZH_CN2RU");
    if (tgt == QLatin1String("es")) return QStringLiteral("ZH_CN2SP");
    return {};
}

QString decodeHtmlEntities(const QString& htmlText) {
    QString s = htmlText;
    static const QRegularExpression kBrRe(QStringLiteral(R"(<br\s*/?>)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kTagRe(QStringLiteral(R"(<[^>]+>)"));
    s.replace(kBrRe, QStringLiteral("\n"));
    s.remove(kTagRe);
    s.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    s.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    s.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    s.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    s.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    s.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    static const QRegularExpression kDecRe(QStringLiteral(R"(&#(\d+);)"));
    QRegularExpressionMatchIterator decIt = kDecRe.globalMatch(s);
    QVector<QRegularExpressionMatch> decMatches;
    while (decIt.hasNext()) decMatches.push_back(decIt.next());
    for (int i = decMatches.size() - 1; i >= 0; --i) {
        bool ok = false;
        const char32_t cp = static_cast<char32_t>(decMatches[i].captured(1).toUInt(&ok, 10));
        if (ok && cp > 0 && cp <= 0x10FFFF) {
            s.replace(decMatches[i].capturedStart(), decMatches[i].capturedLength(), QString::fromUcs4(&cp, 1));
        }
    }
    static const QRegularExpression kHexRe(QStringLiteral(R"(&#x([0-9a-fA-F]+);)"), QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator hexIt = kHexRe.globalMatch(s);
    QVector<QRegularExpressionMatch> hexMatches;
    while (hexIt.hasNext()) hexMatches.push_back(hexIt.next());
    for (int i = hexMatches.size() - 1; i >= 0; --i) {
        bool ok = false;
        const char32_t cp = static_cast<char32_t>(hexMatches[i].captured(1).toUInt(&ok, 16));
        if (ok && cp > 0 && cp <= 0x10FFFF) {
            s.replace(hexMatches[i].capturedStart(), hexMatches[i].capturedLength(), QString::fromUcs4(&cp, 1));
        }
    }
    // Decode &amp; last so sequences like &amp;lt; never double-unescape.
    s.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return s;
}

QStringList splitLongLineByPunctuation(const QString& line, int maxChars) {
    QStringList parts;
    const int limit = std::max(32, maxChars);
    int pos = 0;
    const int len = static_cast<int>(line.size());
    while (pos < len) {
        if (len - pos <= limit) {
            const QString tail = line.mid(pos).trimmed();
            if (!tail.isEmpty()) parts.push_back(tail);
            break;
        }
        int cut = -1;
        const int searchStart = pos + limit / 2;
        const int searchEnd = pos + limit;
        // Prefer sentence-ending punctuation, then clause punctuation, then whitespace
        for (int i = searchEnd - 1; i >= searchStart; --i) {
            const QChar c = line.at(i);
            if (c == QStringLiteral("。").at(0) || c == QStringLiteral("？").at(0) ||
                c == QStringLiteral("！").at(0) || c == QStringLiteral("；").at(0)) {
                cut = i + 1;
                break;
            }
            if ((c == QLatin1Char('.') || c == QLatin1Char('?') || c == QLatin1Char('!') ||
                 c == QLatin1Char(';')) && i + 1 < len && line.at(i + 1).isSpace()) {
                cut = i + 1;
                break;
            }
        }
        if (cut < 0) {
            for (int i = searchEnd - 1; i >= searchStart; --i) {
                const QChar c = line.at(i);
                if (c == QStringLiteral("，").at(0) || c == QLatin1Char(',')) {
                    cut = i + 1;
                    break;
                }
            }
        }
        if (cut < 0) {
            for (int i = searchEnd - 1; i >= searchStart; --i) {
                if (line.at(i).isSpace()) {
                    cut = i + 1;
                    break;
                }
            }
        }
        if (cut <= pos) {
            cut = searchEnd;
        }
        const QString seg = line.mid(pos, cut - pos).trimmed();
        if (!seg.isEmpty()) parts.push_back(seg);
        pos = cut;
    }
    return parts;
}

QVector<QStringList> splitLinesIntoCharChunks(const QString& text, int maxCharsPerChunk) {
    QVector<QStringList> chunks;
    const int limit = std::max(32, maxCharsPerChunk);
    const QStringList lines = text.split(QLatin1Char('\n'));
    QStringList current;
    int currentChars = 0;

    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) continue;
        if (line.size() > limit) {
            if (!current.isEmpty()) {
                chunks.push_back(std::move(current));
                current.clear();
                currentChars = 0;
            }
            chunks.push_back(QStringList{line});
            continue;
        }
        const int sep = current.isEmpty() ? 0 : 1;
        if (!current.isEmpty() && currentChars + sep + static_cast<int>(line.size()) > limit) {
            chunks.push_back(std::move(current));
            current.clear();
            currentChars = 0;
        }
        currentChars += (current.isEmpty() ? 0 : 1) + static_cast<int>(line.size());
        current.push_back(line);
    }
    if (!current.isEmpty()) {
        chunks.push_back(std::move(current));
    }
    return chunks;
}

QVector<BuiltHttpRequest> buildYoudaoChunkRequests(
    const QString& text,
    const QString& targetLang,
    int maxChars) {
    QVector<BuiltHttpRequest> reqs;
    const int limit = std::max(32, maxChars);
    TranslateConfig ydCfg;
    ydCfg.provider = QStringLiteral("youdao_free");
    ydCfg.apiUrl = QStringLiteral("https://m.youdao.com/translate");
    ydCfg.targetLang = targetLang;

    const QVector<QStringList> lineChunks = splitLinesIntoCharChunks(text, limit);
    for (const QStringList& chunk : lineChunks) {
        if (chunk.size() == 1 && chunk.first().size() > limit) {
            const QStringList parts = splitLongLineByPunctuation(chunk.first(), limit);
            for (const QString& part : parts) {
                BuiltHttpRequest r = buildTranslateRequest(ydCfg, part, targetLang);
                if (r.error.isEmpty()) reqs.push_back(std::move(r));
            }
        } else {
            BuiltHttpRequest r = buildTranslateRequest(ydCfg, chunk.join(QLatin1Char('\n')), targetLang);
            if (r.error.isEmpty()) reqs.push_back(std::move(r));
        }
    }
    return reqs;
}

BuiltHttpRequest buildTranslateRequest(
    const TranslateConfig& cfg,
    const QString& text,
    const QString& targetLangOverride,
    const QString& fixedSaltOrTokenForTest) {
    BuiltHttpRequest req;
    const QString trimmedText = text.trimmed();
    if (trimmedText.isEmpty()) {
        req.error = QStringLiteral("翻译内容不能为空");
        return req;
    }

    const QString target = targetLangOverride.isEmpty() ? cfg.targetLang : targetLangOverride;
    QString url = cfg.apiUrl.trimmed();
    const TranslateProviderPreset* preset = findProviderPreset(cfg.provider);
    if (preset && !preset->defaultUrl.isEmpty()) {
        if (url.isEmpty()) {
            url = preset->defaultUrl;
        } else {
            // Avoid sending requests to another preset's hardcoded endpoint after switching engines.
            for (const auto& other : providerPresets()) {
                if (other.id != cfg.provider && !other.defaultUrl.isEmpty() && url == other.defaultUrl) {
                    url = preset->defaultUrl;
                    break;
                }
            }
        }
    }

    if (cfg.provider == QLatin1String("google_free")) {
        if (!url.startsWith(QStringLiteral("http"), Qt::CaseInsensitive)) {
            url = QStringLiteral("https://translate.googleapis.com/translate_a/single");
        }
        const QString tl = mapGoogleTarget(target);
        const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(text));
        const QString sep = url.contains(QLatin1Char('?')) ? QStringLiteral("&") : QStringLiteral("?");
        if (encoded.size() <= 1400) {
            req.method = QStringLiteral("GET");
            req.url = QStringLiteral("%1%2client=gtx&sl=auto&tl=%3&dt=t&q=%4").arg(url, sep, tl, encoded);
            req.contentType.clear();
        } else {
            req.method = QStringLiteral("POST");
            req.url = QStringLiteral("%1%2client=gtx&sl=auto&tl=%3&dt=t").arg(url, sep, tl);
            req.contentType = QStringLiteral("application/x-www-form-urlencoded; charset=utf-8");
            req.body = (QStringLiteral("q=") + encoded).toUtf8();
        }
        return req;
    }

    if (cfg.provider == QLatin1String("youdao_free")) {
        if (!url.startsWith(QStringLiteral("http"), Qt::CaseInsensitive)) {
            url = QStringLiteral("https://m.youdao.com/translate");
        }
        const QString ydType = mapYoudaoMobileType(text, target);
        const QString effType = ydType.isEmpty() ? QStringLiteral("AUTO") : ydType;
        req.method = QStringLiteral("POST");
        req.url = url;
        req.contentType = QStringLiteral("application/x-www-form-urlencoded; charset=utf-8");
        req.headers.push_back({QStringLiteral("User-Agent"), QStringLiteral("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36")});
        req.headers.push_back({QStringLiteral("Referer"), QStringLiteral("https://m.youdao.com/translate")});
        req.body = (QStringLiteral("inputtext=") +
                    QString::fromLatin1(QUrl::toPercentEncoding(text)) +
                    QStringLiteral("&type=") + effType).toUtf8();
        return req;
    }

    if (cfg.provider == QLatin1String("azure_translator")) {
        if (url.isEmpty() || !url.startsWith(QStringLiteral("http"), Qt::CaseInsensitive)) {
            url = QStringLiteral("https://api.cognitive.microsofttranslator.com/translate");
        }
        const QString key = cfg.apiKey.trimmed();
        if (key.isEmpty()) {
            req.error = QStringLiteral("请先填写微软 Azure Translator API 密钥");
            return req;
        }
        const QString sep = url.contains(QLatin1Char('?')) ? QStringLiteral("&") : QStringLiteral("?");
        req.method = QStringLiteral("POST");
        req.url = QStringLiteral("%1%2api-version=3.0&to=%3").arg(url, sep, mapBingTarget(target));
        req.contentType = QStringLiteral("application/json; charset=utf-8");
        req.headers.push_back({QStringLiteral("Ocp-Apim-Subscription-Key"), key});
        if (!cfg.appId.trimmed().isEmpty()) {
            req.headers.push_back({QStringLiteral("Ocp-Apim-Subscription-Region"), cfg.appId.trimmed()});
        }
        applyHeaderLines(req.headers, cfg.extraHeaders, cfg);

        QJsonObject item;
        item[QStringLiteral("Text")] = text;
        req.body = QJsonDocument(QJsonArray{item}).toJson(QJsonDocument::Compact);
        return req;
    }

    if (cfg.provider == QLatin1String("gemini")) {
        const QString key = cfg.apiKey.trimmed();
        if (key.isEmpty()) {
            req.error = QStringLiteral("请先填写 Google AI Studio API Key");
            return req;
        }
        const QString model = cfg.model.trimmed().isEmpty() ? QStringLiteral("gemini-3.8-flash") : cfg.model.trimmed();
        url = completeBaseUrl(cfg.provider, url);
        if (url.contains(QStringLiteral("{{model}}"))) {
            url.replace(QStringLiteral("{{model}}"), model);
        } else if (url.endsWith(QStringLiteral("/models"))) {
            url += QLatin1Char('/') + model + QStringLiteral(":generateContent");
        } else if (url.endsWith(QStringLiteral("/models/"))) {
            url += model + QStringLiteral(":generateContent");
        }
        req.method = QStringLiteral("POST");
        req.url = url;
        req.contentType = QStringLiteral("application/json; charset=utf-8");
        req.headers.push_back({QStringLiteral("x-goog-api-key"), key});

        QJsonObject sysPart;
        sysPart[QStringLiteral("text")] = resolvedSystemPrompt(cfg, target);
        QJsonObject sysInst;
        sysInst[QStringLiteral("parts")] = QJsonArray{sysPart};

        QJsonObject usrPart;
        usrPart[QStringLiteral("text")] = resolvedUserPrompt(cfg, text, target);
        QJsonObject contentObj;
        contentObj[QStringLiteral("role")] = QStringLiteral("user");
        contentObj[QStringLiteral("parts")] = QJsonArray{usrPart};

        QJsonObject genCfg;
        genCfg[QStringLiteral("temperature")] = std::clamp(cfg.temperature, 0.0, 2.0);
        if (cfg.topP > 0.0 && cfg.topP < 0.999) {
            genCfg[QStringLiteral("topP")] = std::clamp(cfg.topP, 0.0, 1.0);
        }
        if (cfg.maxTokens > 0) {
            genCfg[QStringLiteral("maxOutputTokens")] = std::clamp(cfg.maxTokens, 1, 65536);
        }
        if (!cfg.thinkingLevel.isEmpty()) {
            QJsonObject thinkCfg;
            if (model.contains(QLatin1String("gemini-2.5"), Qt::CaseInsensitive) ||
                model.contains(QLatin1String("gemini-2.0"), Qt::CaseInsensitive)) {
                int budget = 1024;
                if (cfg.thinkingLevel == QLatin1String("off")) budget = 0;
                else if (cfg.thinkingLevel == QLatin1String("medium")) budget = 4096;
                else if (cfg.thinkingLevel == QLatin1String("high")) budget = 8192;
                thinkCfg[QStringLiteral("thinkingBudget")] = budget;
            } else {
                thinkCfg[QStringLiteral("thinkingLevel")] =
                    (cfg.thinkingLevel == QLatin1String("off")) ? QStringLiteral("minimal") : cfg.thinkingLevel;
            }
            genCfg[QStringLiteral("thinkingConfig")] = thinkCfg;
        }

        QJsonObject payload;
        payload[QStringLiteral("system_instruction")] = sysInst;
        payload[QStringLiteral("contents")] = QJsonArray{contentObj};
        payload[QStringLiteral("generationConfig")] = genCfg;

        QString bodyErr;
        if (!applyExtraBodyJson(payload, cfg.extraBody, &bodyErr)) {
            req.error = bodyErr;
            return req;
        }
        applyHeaderLines(req.headers, cfg.extraHeaders, cfg);

        req.body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        return req;
    }

    if (url.isEmpty()) {
        req.error = QStringLiteral("请先在设置中填写翻译 API 接口地址");
        return req;
    }
    url = completeBaseUrl(cfg.provider, url);
    req.url = url;

    if (isOpenAiStyleProvider(cfg.provider)) {
        if (preset && preset->needsKey && cfg.apiKey.trimmed().isEmpty()) {
            req.error = QStringLiteral("请先在设置中填写 %1 的 API Key").arg(preset->displayName);
            return req;
        }
        req.contentType = QStringLiteral("application/json; charset=utf-8");
        if (!cfg.apiKey.trimmed().isEmpty()) {
            req.headers.push_back({QStringLiteral("Authorization"), QStringLiteral("Bearer ") + cfg.apiKey.trimmed()});
        }
        const QString defaultModel = (preset && !preset->models.isEmpty()) ? preset->models.first() : QStringLiteral("gpt-4o-mini");
        const QString model = cfg.model.trimmed().isEmpty() ? defaultModel : cfg.model.trimmed();

        QJsonObject payload;
        payload[QStringLiteral("model")] = model;

        const bool isQwenMt = (cfg.provider == QLatin1String("qwen") &&
                               model.startsWith(QLatin1String("qwen-mt-"), Qt::CaseInsensitive));
        const bool isOpenAiReasoning = (cfg.provider == QLatin1String("openai") &&
                                        (model.startsWith(QLatin1String("o1"), Qt::CaseInsensitive) ||
                                         model.startsWith(QLatin1String("o3"), Qt::CaseInsensitive) ||
                                         model.startsWith(QLatin1String("o4"), Qt::CaseInsensitive) ||
                                         model.startsWith(QLatin1String("gpt-5"), Qt::CaseInsensitive)));
        const bool isDeepSeekReasoner = (cfg.provider == QLatin1String("deepseek") &&
                                         model.contains(QLatin1String("reasoner"), Qt::CaseInsensitive));

        if (isQwenMt) {
            // Alibaba DashScope qwen-mt-* requires a single user message + translation_options (no system role)
            QJsonObject usrMsg;
            usrMsg[QStringLiteral("role")] = QStringLiteral("user");
            usrMsg[QStringLiteral("content")] = text;
            QJsonObject transOpts;
            transOpts[QStringLiteral("source_lang")] = QStringLiteral("auto");
            transOpts[QStringLiteral("target_lang")] = mapQwenMtTarget(target);
            payload[QStringLiteral("messages")] = QJsonArray{usrMsg};
            payload[QStringLiteral("translation_options")] = transOpts;
        } else {
            QJsonObject sysMsg;
            sysMsg[QStringLiteral("role")] = QStringLiteral("system");
            sysMsg[QStringLiteral("content")] = resolvedSystemPrompt(cfg, target);
            QJsonObject usrMsg;
            usrMsg[QStringLiteral("role")] = QStringLiteral("user");
            usrMsg[QStringLiteral("content")] = resolvedUserPrompt(cfg, text, target);
            payload[QStringLiteral("messages")] = QJsonArray{sysMsg, usrMsg};

            if (!isOpenAiReasoning && !isDeepSeekReasoner) {
                payload[QStringLiteral("temperature")] = std::clamp(cfg.temperature, 0.0, 2.0);
                if (cfg.topP > 0.0 && cfg.topP < 0.999) {
                    payload[QStringLiteral("top_p")] = std::clamp(cfg.topP, 0.0, 1.0);
                }
            }
            if (cfg.thinkingLevel == QLatin1String("low") ||
                cfg.thinkingLevel == QLatin1String("medium") ||
                cfg.thinkingLevel == QLatin1String("high")) {
                payload[QStringLiteral("reasoning_effort")] = cfg.thinkingLevel;
            }
        }

        if (cfg.maxTokens > 0) {
            payload[isOpenAiReasoning ? QStringLiteral("max_completion_tokens") : QStringLiteral("max_tokens")] =
                std::clamp(cfg.maxTokens, 1, 65536);
        }

        QString bodyErr;
        if (!applyExtraBodyJson(payload, cfg.extraBody, &bodyErr)) {
            req.error = bodyErr;
            return req;
        }
        applyHeaderLines(req.headers, cfg.extraHeaders, cfg);

        req.body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        return req;
    }

    if (cfg.provider == QLatin1String("claude")) {
        const QString key = cfg.apiKey.trimmed();
        if (key.isEmpty()) {
            req.error = QStringLiteral("请先填写 Anthropic Claude API Key");
            return req;
        }
        req.contentType = QStringLiteral("application/json; charset=utf-8");
        req.headers.push_back({QStringLiteral("x-api-key"), key});
        req.headers.push_back({QStringLiteral("anthropic-version"), QStringLiteral("2023-06-01")});

        const QString model = cfg.model.trimmed().isEmpty()
            ? QStringLiteral("claude-haiku-4-5")
            : cfg.model.trimmed();
        QJsonObject usrMsg;
        usrMsg[QStringLiteral("role")] = QStringLiteral("user");
        usrMsg[QStringLiteral("content")] = resolvedUserPrompt(cfg, text, target);

        QJsonObject payload;
        payload[QStringLiteral("model")] = model;
        int maxTok = (cfg.maxTokens > 0) ? std::clamp(cfg.maxTokens, 1, 65536) : 4096;

        const bool useThinking = (cfg.thinkingLevel == QLatin1String("low") ||
                                  cfg.thinkingLevel == QLatin1String("medium") ||
                                  cfg.thinkingLevel == QLatin1String("high"));
        if (useThinking) {
            const int budget = (cfg.thinkingLevel == QLatin1String("low")) ? 1024
                : (cfg.thinkingLevel == QLatin1String("medium") ? 4096 : 8192);
            maxTok = std::max(maxTok, budget + 2048);
            QJsonObject tObj;
            tObj[QStringLiteral("type")] = QStringLiteral("enabled");
            tObj[QStringLiteral("budget_tokens")] = budget;
            payload[QStringLiteral("thinking")] = tObj;
        } else if (cfg.topP > 0.0 && cfg.topP < 0.999) {
            // Claude 4.5+ forbids specifying both temperature and top_p simultaneously
            payload[QStringLiteral("top_p")] = std::clamp(cfg.topP, 0.0, 1.0);
        } else {
            payload[QStringLiteral("temperature")] = std::clamp(cfg.temperature, 0.0, 1.0);
        }

        payload[QStringLiteral("max_tokens")] = maxTok;
        payload[QStringLiteral("system")] = resolvedSystemPrompt(cfg, target);
        payload[QStringLiteral("messages")] = QJsonArray{usrMsg};

        QString bodyErr;
        if (!applyExtraBodyJson(payload, cfg.extraBody, &bodyErr)) {
            req.error = bodyErr;
            return req;
        }
        applyHeaderLines(req.headers, cfg.extraHeaders, cfg);

        req.body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        return req;
    }

    if (cfg.provider == QLatin1String("deepl")) {
        if (cfg.apiKey.trimmed().isEmpty()) {
            req.error = QStringLiteral("请先在设置中填写 DeepL API Key");
            return req;
        }
        req.contentType = QStringLiteral("application/json; charset=utf-8");
        req.headers.push_back({QStringLiteral("Authorization"), QStringLiteral("DeepL-Auth-Key ") + cfg.apiKey.trimmed()});

        QJsonObject payload;
        payload[QStringLiteral("text")] = QJsonArray{text};
        payload[QStringLiteral("target_lang")] = mapDeepLTarget(target);
        applyHeaderLines(req.headers, cfg.extraHeaders, cfg);
        req.body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        return req;
    }

    if (cfg.provider == QLatin1String("deeplx")) {
        req.contentType = QStringLiteral("application/json; charset=utf-8");
        if (!cfg.apiKey.trimmed().isEmpty()) {
            req.headers.push_back({QStringLiteral("Authorization"), QStringLiteral("Bearer ") + cfg.apiKey.trimmed()});
        }
        QJsonObject payload;
        payload[QStringLiteral("text")] = text;
        payload[QStringLiteral("source_lang")] = QStringLiteral("AUTO");
        payload[QStringLiteral("target_lang")] = mapDeepLTarget(target);
        applyHeaderLines(req.headers, cfg.extraHeaders, cfg);
        req.body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        return req;
    }

    if (cfg.provider == QLatin1String("baidu")) {
        const QString appId = cfg.appId.trimmed();
        const QString secret = cfg.apiKey.trimmed();
        if (appId.isEmpty() || secret.isEmpty()) {
            req.error = QStringLiteral("百度翻译需要同时填写 AppID 与密钥 (API Key)");
            return req;
        }
        req.contentType = QStringLiteral("application/x-www-form-urlencoded; charset=utf-8");
        const QString salt = fixedSaltOrTokenForTest.isEmpty()
            ? QString::number(QRandomGenerator::global()->bounded(10000000, 99999999))
            : fixedSaltOrTokenForTest;
        const QByteArray signSrc = (appId + text + salt + secret).toUtf8();
        const QString sign = QString::fromLatin1(
            QCryptographicHash::hash(signSrc, QCryptographicHash::Md5).toHex());

        auto enc = [](const QString& v) {
            return QString::fromLatin1(QUrl::toPercentEncoding(v));
        };
        const QString form = QStringLiteral("q=%1&from=auto&to=%2&appid=%3&salt=%4&sign=%5")
                                 .arg(enc(text), enc(mapBaiduTarget(target)), enc(appId), enc(salt), enc(sign));
        req.body = form.toUtf8();
        applyHeaderLines(req.headers, cfg.extraHeaders, cfg);
        return req;
    }

    // custom_json
    req.contentType = QStringLiteral("application/json; charset=utf-8");
    applyHeaderLines(req.headers, cfg.customAuthHeader, cfg);
    applyHeaderLines(req.headers, cfg.extraHeaders, cfg);

    // Single-pass token substitution so translated source text containing `{{key}}`
    // can never be re-substituted with the user's API key.
    QString body;
    const QString& tmpl = cfg.customBody;
    body.reserve(tmpl.size() + text.size() + 64);
    for (qsizetype i = 0; i < tmpl.size();) {
        if (tmpl.mid(i, 2) == QLatin1String("{{")) {
            const qsizetype close = tmpl.indexOf(QLatin1String("}}"), i + 2);
            if (close > i + 2) {
                const QString token = tmpl.mid(i, close - i + 2);
                if (token == QLatin1String("{{text_json}}")) {
                    body += jsonQuotedString(text);
                } else if (token == QLatin1String("{{text}}")) {
                    body += text;
                } else if (token == QLatin1String("{{target}}")) {
                    body += target;
                } else if (token == QLatin1String("{{target_name}}")) {
                    body += targetLanguageName(target);
                } else if (token == QLatin1String("{{key}}")) {
                    body += cfg.apiKey.trimmed();
                } else if (token == QLatin1String("{{model}}")) {
                    body += cfg.model.trimmed();
                } else {
                    body += token;
                }
                i = close + 2;
                continue;
            }
        }
        body += tmpl[i++];
    }
    req.body = body.toUtf8();
    return req;
}

QVector<BuiltHttpRequest> buildMyMemoryFallbackRequests(
    const QString& text,
    const QString& targetLang) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) return {};

    constexpr int kMaxChunkBytes = 420;
    QStringList pieces;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        if (line.toUtf8().size() <= kMaxChunkBytes) {
            pieces.push_back(line);
        } else {
            appendSplitLongLine(pieces, line, kMaxChunkBytes);
        }
    }

    QStringList chunks;
    QString current;
    int currentBytes = 0;
    for (const QString& piece : pieces) {
        const int pieceBytes = piece.toUtf8().size();
        const int sepBytes = current.isEmpty() ? 0 : 1;
        if (!current.isEmpty() && currentBytes + sepBytes + pieceBytes > kMaxChunkBytes) {
            chunks.push_back(current);
            current = piece;
            currentBytes = pieceBytes;
        } else {
            if (!current.isEmpty()) {
                current.append(QLatin1Char('\n'));
                currentBytes += 1;
            }
            current.append(piece);
            currentBytes += pieceBytes;
        }
    }
    if (!current.isEmpty()) {
        chunks.push_back(current);
    }

    const QString tl = mapMyMemoryTarget(targetLang);
    QVector<BuiltHttpRequest> reqs;
    reqs.reserve(chunks.size());
    for (const QString& chunk : chunks) {
        if (chunk.trimmed().isEmpty()) continue;
        BuiltHttpRequest r;
        r.method = QStringLiteral("GET");
        const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(chunk));
        r.url = QStringLiteral("https://api.mymemory.translated.net/get?q=%1&langpair=autodetect|%2")
                    .arg(encoded, tl);
        r.contentType.clear();
        reqs.push_back(std::move(r));
    }
    return reqs;
}

TranslateResult parseMyMemoryResponse(
    int httpStatus,
    const QByteArray& rawBody) {
    TranslateResult res;
    res.httpStatus = httpStatus;

    QJsonParseError jerr{};
    const QJsonDocument doc = QJsonDocument::fromJson(rawBody, &jerr);
    if (jerr.error != QJsonParseError::NoError || !doc.isObject()) {
        res.error = QStringLiteral("MyMemory 返回非有效 JSON (HTTP %1)").arg(httpStatus);
        return res;
    }
    if (httpStatus < 200 || httpStatus >= 300) {
        res.error = QStringLiteral("MyMemory 返回错误 (HTTP %1)").arg(httpStatus);
        return res;
    }

    const QJsonObject obj = doc.object();
    const int respStatus = obj.value(QStringLiteral("responseStatus")).toInt(0);
    if (respStatus != 200 || obj.value(QStringLiteral("quotaFinished")).toBool(false)) {
        res.error = QStringLiteral("MyMemory 备用接口配额已用尽或限流 (status=%1)").arg(respStatus);
        return res;
    }

    const QString txt = extractJsonPath(obj, QStringLiteral("responseData.translatedText")).trimmed();
    if (txt.isEmpty() ||
        txt.contains(QStringLiteral("MYMEMORY WARNING"), Qt::CaseInsensitive) ||
        txt.contains(QStringLiteral("QUERY LENGTH LIMIT EXCEEDED"), Qt::CaseInsensitive)) {
        res.error = QStringLiteral("MyMemory 备用接口未返回有效译文");
        return res;
    }

    res.translatedText = txt;
    return res;
}

bool shouldFallbackGoogleFreeToMyMemory(
    const TranslateConfig& cfg,
    const BuiltHttpRequest& primaryReq,
    int httpStatus,
    const QString& transportError,
    const TranslateResult& parsed) {
    if (cfg.provider != QLatin1String("google_free")) return false;
    const QUrl u(primaryReq.url);
    if (u.host().compare(QStringLiteral("translate.googleapis.com"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    if (!transportError.trimmed().isEmpty()) return true;
    if (httpStatus == 429 || httpStatus == 403 || httpStatus >= 500) return true;
    if (!parsed.error.isEmpty() &&
        (parsed.error.contains(QStringLiteral("非有效 JSON")) ||
         parsed.error.contains(QStringLiteral("返回了网页")))) {
        return true;
    }
    return false;
}

TranslateResult parseTranslateResponse(
    const TranslateConfig& cfg,
    int httpStatus,
    const QByteArray& rawBody) {
    TranslateResult res;
    res.httpStatus = httpStatus;

    if (cfg.provider == QLatin1String("youdao_free")) {
        if (httpStatus < 200 || httpStatus >= 300) {
            res.error = QStringLiteral("HTTP %1 · 有道翻译请求失败").arg(httpStatus);
            return res;
        }
        const QString html = QString::fromUtf8(rawBody);
        static const QRegularExpression kUlRe(
            QStringLiteral(R"(<ul[^>]*id\s*=\s*["']translateResult["'][^>]*>(.*?)</ul>)"),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
        const QRegularExpressionMatch ulMatch = kUlRe.match(html);
        if (ulMatch.hasMatch()) {
            static const QRegularExpression kLiRe(
                QStringLiteral(R"(<li[^>]*>(.*?)</li>)"),
                QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
            QRegularExpressionMatchIterator it = kLiRe.globalMatch(ulMatch.captured(1));
            QStringList items;
            while (it.hasNext()) {
                const QString decoded = decodeHtmlEntities(it.next().captured(1)).trimmed();
                if (!decoded.isEmpty()) {
                    items.push_back(decoded);
                }
            }
            const QString combined = items.join(QLatin1Char('\n')).trimmed();
            if (!combined.isEmpty()) {
                res.translatedText = combined;
                return res;
            }
        }
        res.error = QStringLiteral("有道免费翻译未返回有效译文（HTTP %1）").arg(httpStatus);
        return res;
    }

    QJsonParseError jerr{};
    const QJsonDocument doc = QJsonDocument::fromJson(rawBody, &jerr);
    if (jerr.error != QJsonParseError::NoError || doc.isNull()) {
        if (httpStatus == 429) {
            res.error = QStringLiteral("HTTP 429 · 请求过于频繁或当前代理节点出口 IP 已被限流（请切换代理节点，或在设置中改用 DeepSeek / 智谱 / Gemini 等 API）");
            return res;
        }
        if (looksLikeHtmlResponse(rawBody)) {
            if (httpStatus == 403) {
                res.error = QStringLiteral("HTTP 403 · 翻译服务拒绝当前出口 IP 访问，请切换代理节点或检查 API 配置");
            } else if (httpStatus >= 500) {
                res.error = QStringLiteral("HTTP %1 · 翻译服务暂时不可用或代理连接异常，请稍后重试或切换节点").arg(httpStatus);
            } else {
                res.error = QStringLiteral("HTTP %1 · 接口返回了网页而非 JSON（可能被代理/防火墙拦截或接口地址有误）").arg(httpStatus);
            }
            return res;
        }
        const QString preview = QString::fromUtf8(rawBody.left(300)).trimmed();
        res.error = QStringLiteral("HTTP %1 · 响应非有效 JSON: %2")
                        .arg(httpStatus)
                        .arg(preview.isEmpty() ? jerr.errorString() : preview);
        return res;
    }

    const QJsonValue rootVal = doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array());

    if (httpStatus < 200 || httpStatus >= 300) {
        QString errMsg = extractJsonPath(rootVal, QStringLiteral("error.message"));
        if (errMsg.isEmpty()) errMsg = extractJsonPath(rootVal, QStringLiteral("message"));
        if (errMsg.isEmpty()) errMsg = extractJsonPath(rootVal, QStringLiteral("error_msg"));
        if (errMsg.isEmpty()) errMsg = QString::fromUtf8(rawBody.left(240)).trimmed();
        res.error = QStringLiteral("接口返回错误 (HTTP %1): %2").arg(httpStatus).arg(errMsg);
        return res;
    }

    if (cfg.provider == QLatin1String("google_free")) {
        if (!doc.isArray()) {
            res.error = QStringLiteral("Google 免费翻译响应格式异常");
            return res;
        }
        const QJsonArray segs = doc.array().at(0).toArray();
        QString combined;
        for (const QJsonValue& segVal : segs) {
            const QString piece = segVal.toArray().at(0).toString();
            if (!piece.isEmpty()) combined += piece;
        }
        if (!combined.trimmed().isEmpty()) {
            res.translatedText = combined.trimmed();
            return res;
        }
        res.error = QStringLiteral("Google 免费翻译未返回有效译文");
        return res;
    }

    if (cfg.provider == QLatin1String("azure_translator")) {
        const QJsonArray arr = doc.array();
        if (!arr.isEmpty()) {
            const QString txt = extractJsonPath(arr.at(0), QStringLiteral("translations.0.text")).trimmed();
            if (!txt.isEmpty()) {
                res.translatedText = txt;
                return res;
            }
        }
        res.error = QStringLiteral("微软 Azure 翻译未返回有效译文");
        return res;
    }

    if (cfg.provider == QLatin1String("gemini")) {
        const QJsonObject rootObj = doc.object();
        const QJsonArray cands = rootObj.value(QStringLiteral("candidates")).toArray();
        if (!cands.isEmpty()) {
            const QJsonObject cand0 = cands.at(0).toObject();
            const QJsonArray parts = cand0.value(QStringLiteral("content")).toObject().value(QStringLiteral("parts")).toArray();
            QString combined;
            for (const QJsonValue& pv : parts) {
                const QJsonObject po = pv.toObject();
                if (po.value(QStringLiteral("thought")).toBool(false)) continue;
                combined += po.value(QStringLiteral("text")).toString();
            }
            if (!combined.trimmed().isEmpty()) {
                res.translatedText = combined.trimmed();
                return res;
            }
            const QString finishReason = cand0.value(QStringLiteral("finishReason")).toString();
            if (!finishReason.isEmpty()) {
                res.error = QStringLiteral("Gemini 未生成译文（原因：%1）").arg(finishReason);
                return res;
            }
        }
        const QString blockReason = extractJsonPath(rootVal, QStringLiteral("promptFeedback.blockReason"));
        if (!blockReason.isEmpty()) {
            res.error = QStringLiteral("Gemini 请求被拦截：%1").arg(blockReason);
            return res;
        }
        const QString apiErr = extractJsonPath(rootVal, QStringLiteral("error.message"));
        res.error = apiErr.isEmpty() ? QStringLiteral("未在 Gemini 响应中找到译文内容") : apiErr;
        return res;
    }

    if (cfg.provider == QLatin1String("claude")) {
        const QJsonArray content = doc.object().value(QStringLiteral("content")).toArray();
        QString combined;
        for (const QJsonValue& item : content) {
            const QJsonObject obj = item.toObject();
            if (obj.value(QStringLiteral("type")).toString() == QLatin1String("text")) {
                combined += obj.value(QStringLiteral("text")).toString();
            }
        }
        if (!combined.trimmed().isEmpty()) {
            res.translatedText = combined.trimmed();
            return res;
        }
        const QString apiErr = extractJsonPath(rootVal, QStringLiteral("error.message"));
        res.error = apiErr.isEmpty() ? QStringLiteral("未在 Claude 响应中找到译文内容") : apiErr;
        return res;
    }

    if (isOpenAiStyleProvider(cfg.provider)) {
        const QString txt = extractJsonPath(rootVal, QStringLiteral("choices.0.message.content")).trimmed();
        if (!txt.isEmpty()) {
            res.translatedText = txt;
            return res;
        }
        const QString apiErr = extractJsonPath(rootVal, QStringLiteral("error.message"));
        res.error = apiErr.isEmpty() ? QStringLiteral("未在响应中找到 choices[0].message.content") : apiErr;
        return res;
    }

    if (cfg.provider == QLatin1String("deepl")) {
        const QJsonArray arr = doc.object().value(QStringLiteral("translations")).toArray();
        QStringList out;
        for (const QJsonValue& item : arr) {
            const QString t = item.toObject().value(QStringLiteral("text")).toString();
            if (!t.isEmpty()) out.push_back(t);
        }
        if (!out.isEmpty()) {
            res.translatedText = out.join(QLatin1Char('\n'));
            return res;
        }
        const QString msg = extractJsonPath(rootVal, QStringLiteral("message"));
        res.error = msg.isEmpty() ? QStringLiteral("DeepL 响应未包含 translations") : msg;
        return res;
    }

    if (cfg.provider == QLatin1String("deeplx")) {
        const int code = doc.object().value(QStringLiteral("code")).toInt(200);
        const QString dataTxt = doc.object().value(QStringLiteral("data")).toString().trimmed();
        if (code == 200 && !dataTxt.isEmpty()) {
            res.translatedText = dataTxt;
            return res;
        }
        const QString msg = extractJsonPath(rootVal, QStringLiteral("message"));
        res.error = msg.isEmpty() ? QStringLiteral("DeepLX 响应未包含译文 data") : msg;
        return res;
    }

    if (cfg.provider == QLatin1String("baidu")) {
        const QJsonObject obj = doc.object();
        const QString errCode = valueToString(obj.value(QStringLiteral("error_code")));
        if (!errCode.isEmpty() && errCode != QLatin1String("52000")) {
            const QString errMsg = obj.value(QStringLiteral("error_msg")).toString();
            res.error = QStringLiteral("百度翻译错误 (%1): %2").arg(errCode, errMsg);
            return res;
        }
        const QJsonArray arr = obj.value(QStringLiteral("trans_result")).toArray();
        QStringList out;
        for (const QJsonValue& item : arr) {
            out.push_back(item.toObject().value(QStringLiteral("dst")).toString());
        }
        if (!out.isEmpty()) {
            res.translatedText = out.join(QLatin1Char('\n'));
            return res;
        }
        res.error = QStringLiteral("百度翻译响应未包含 trans_result");
        return res;
    }

    // custom_json
    const QString txt = extractJsonPath(rootVal, cfg.customResultPath);
    if (!txt.isEmpty()) {
        res.translatedText = txt;
        return res;
    }
    res.error = QStringLiteral("未在 JSON 路径 \"%1\" 提取到译文").arg(cfg.customResultPath);
    return res;
}

}  // namespace translator_util

struct TranslateService::Impl {
    struct Job {
        quint64 reqId = 0;
        TranslateConfig cfg;
        QString text;
        QString targetOverride;
    };

    TranslateService* owner = nullptr;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::atomic<bool> stop{false};
    std::thread worker;
    std::chrono::steady_clock::time_point lastReqTime{};

    explicit Impl(TranslateService* o) : owner(o) {
        worker = std::thread([this]() { loop(); });
    }

    ~Impl() {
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

    win_http::HttpResponse dispatchHttp(const BuiltHttpRequest& built, int timeoutSec) {
        std::vector<std::pair<std::wstring, std::wstring>> headers;
        headers.reserve(static_cast<size_t>(built.headers.size()));
        for (const auto& kv : built.headers) {
            headers.emplace_back(kv.first.toStdWString(), kv.second.toStdWString());
        }
        return win_http::request(
            built.method.toStdWString(),
            built.url.toStdWString(),
            std::string(built.body.constData(), static_cast<size_t>(built.body.size())),
            built.contentType.toStdWString(),
            headers,
            std::clamp(timeoutSec, 5, 120) * 1000);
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

            // Respect per-second rate cap (maxRps)
            if (lastReqTime.time_since_epoch().count() != 0) {
                const int minIntervalMs = std::max(16, 1000 / std::clamp(job.cfg.maxRps, 1, 60));
                const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - lastReqTime).count();
                if (elapsedMs < minIntervalMs) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(minIntervalMs - elapsedMs));
                }
            }
            lastReqTime = std::chrono::steady_clock::now();

            TranslateResult out;
            const QString target = job.targetOverride.isEmpty() ? job.cfg.targetLang : job.targetOverride;

            auto paceIfNeeded = [&]() {
                if (lastReqTime.time_since_epoch().count() != 0) {
                    const int minIntervalMs = std::max(16, 1000 / std::clamp(job.cfg.maxRps, 1, 60));
                    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - lastReqTime).count();
                    if (elapsedMs < minIntervalMs) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(minIntervalMs - elapsedMs));
                    }
                }
                lastReqTime = std::chrono::steady_clock::now();
            };

            auto runRawOnce = [&](const TranslateConfig& cfg,
                                  const QString& text,
                                  bool isMyMemory,
                                  BuiltHttpRequest* builtOut,
                                  int* statusOut,
                                  QString* transportErrOut) -> TranslateResult {
                paceIfNeeded();
                TranslateResult res;
                BuiltHttpRequest built;
                if (isMyMemory) {
                    const QVector<BuiltHttpRequest> mm = translator_util::buildMyMemoryFallbackRequests(text, target);
                    if (mm.isEmpty()) {
                        res.error = QStringLiteral("MyMemory 请求为空");
                        return res;
                    }
                    built = mm.first();
                } else {
                    built = translator_util::buildTranslateRequest(cfg, text, target);
                }
                if (builtOut) *builtOut = built;
                if (!built.error.isEmpty()) {
                    res.error = built.error;
                    return res;
                }
                const win_http::HttpResponse http = dispatchHttp(built, cfg.timeoutSec);
                if (statusOut) *statusOut = http.statusCode;
                const QString tErr = QString::fromUtf8(http.error.c_str());
                if (transportErrOut) *transportErrOut = tErr;
                if (!http.error.empty()) {
                    res.error = tErr;
                    return res;
                }
                const QByteArray body(http.body.data(), static_cast<int>(http.body.size()));
                return isMyMemory
                    ? translator_util::parseMyMemoryResponse(http.statusCode, body)
                    : translator_util::parseTranslateResponse(cfg, http.statusCode, body);
            };

            std::function<QStringList(const TranslateConfig&, const QStringList&, int, bool, TranslateResult*, BuiltHttpRequest*, int*, QString*)>
                translateLinesAligned = [&](const TranslateConfig& cfg,
                                            const QStringList& lines,
                                            int maxChars,
                                            bool isMyMemory,
                                            TranslateResult* errOut,
                                            BuiltHttpRequest* firstBuiltOut,
                                            int* firstStatusOut,
                                            QString* firstTransportErrOut) -> QStringList {
                if (stop.load() || lines.isEmpty()) return {};
                if (lines.size() == 1) {
                    const QString& single = lines.first();
                    if (single.size() > maxChars) {
                        const QStringList subParts = translator_util::splitLongLineByPunctuation(single, maxChars);
                        QStringList subOut;
                        subOut.reserve(subParts.size());
                        for (int si = 0; si < subParts.size(); ++si) {
                            if (stop.load()) return {};
                            TranslateResult sr = runRawOnce(
                                cfg, subParts[si], isMyMemory,
                                si == 0 ? firstBuiltOut : nullptr,
                                si == 0 ? firstStatusOut : nullptr,
                                si == 0 ? firstTransportErrOut : nullptr);
                            if (!sr.error.isEmpty()) {
                                if (errOut) *errOut = sr;
                                return {};
                            }
                            QString cleaned = sr.translatedText;
                            cleaned.replace(QLatin1Char('\n'), QLatin1Char(' '));
                            subOut.push_back(cleaned.trimmed());
                        }
                        return QStringList{subOut.join(QLatin1Char(' '))};
                    }
                    TranslateResult sr = runRawOnce(
                        cfg, single, isMyMemory, firstBuiltOut, firstStatusOut, firstTransportErrOut);
                    if (!sr.error.isEmpty()) {
                        if (errOut) *errOut = sr;
                        return {};
                    }
                    QString cleaned = sr.translatedText;
                    cleaned.replace(QLatin1Char('\n'), QLatin1Char(' '));
                    return QStringList{cleaned.trimmed()};
                }

                const QString batchText = lines.join(QLatin1Char('\n'));
                TranslateResult br = runRawOnce(
                    cfg, batchText, isMyMemory, firstBuiltOut, firstStatusOut, firstTransportErrOut);
                if (!br.error.isEmpty()) {
                    if (errOut) *errOut = br;
                    return {};
                }
                const QStringList got = br.translatedText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                if (got.size() == lines.size()) {
                    QStringList trimmed;
                    trimmed.reserve(got.size());
                    for (const QString& g : got) trimmed.push_back(g.trimmed());
                    return trimmed;
                }
                // Engine merged or split newlines: bisect recursively until every block aligns 1:1.
                const int mid = static_cast<int>(lines.size()) / 2;
                const QStringList left = translateLinesAligned(
                    cfg, lines.mid(0, mid), maxChars, isMyMemory, errOut, nullptr, nullptr, nullptr);
                if (left.isEmpty()) return {};
                const QStringList right = translateLinesAligned(
                    cfg, lines.mid(mid), maxChars, isMyMemory, errOut, nullptr, nullptr, nullptr);
                if (right.isEmpty()) return {};
                QStringList merged = left;
                merged.append(right);
                return merged;
            };

            auto translateChunkedAligned = [&](const TranslateConfig& cfg,
                                               const QString& fullText,
                                               int maxChars,
                                               bool isMyMemory,
                                               BuiltHttpRequest* firstBuiltOut,
                                               int* firstStatusOut,
                                               QString* firstTransportErrOut) -> TranslateResult {
                const QVector<QStringList> chunks = translator_util::splitLinesIntoCharChunks(fullText, maxChars);
                const int maxChunks = isMyMemory ? 24 : 40;
                if (chunks.isEmpty() || chunks.size() > maxChunks) {
                    TranslateResult err;
                    err.error = QStringLiteral("待翻译内容过长（超过 %1 批），请缩小选区后重试").arg(maxChunks);
                    return err;
                }
                QStringList allOut;
                TranslateResult errHolder;
                for (int ci = 0; ci < chunks.size(); ++ci) {
                    if (stop.load()) return errHolder;
                    const QStringList piece = translateLinesAligned(
                        cfg, chunks[ci], maxChars, isMyMemory, &errHolder,
                        ci == 0 ? firstBuiltOut : nullptr,
                        ci == 0 ? firstStatusOut : nullptr,
                        ci == 0 ? firstTransportErrOut : nullptr);
                    if (piece.isEmpty()) {
                        if (errHolder.error.isEmpty()) {
                            errHolder.error = QStringLiteral("翻译返回结果为空");
                        }
                        return errHolder;
                    }
                    allOut.append(piece);
                }
                TranslateResult ok;
                ok.translatedText = allOut.join(QLatin1Char('\n'));
                ok.httpStatus = 200;
                return ok;
            };

            auto tryMyMemoryFallback = [&]() -> bool {
                const TranslateResult fb = translateChunkedAligned(
                    job.cfg, job.text, 320, true, nullptr, nullptr, nullptr);
                if (fb.error.isEmpty() && !fb.translatedText.trimmed().isEmpty()) {
                    out = fb;
                    return true;
                }
                return false;
            };
            auto tryYoudaoFallback = [&]() -> bool {
                if (stop.load() || translator_util::mapYoudaoMobileType(job.text, target).isEmpty()) {
                    return false;
                }
                TranslateConfig ydCfg = job.cfg;
                ydCfg.provider = QStringLiteral("youdao_free");
                ydCfg.apiUrl = QStringLiteral("https://m.youdao.com/translate");
                const TranslateResult ydRes = translateChunkedAligned(
                    ydCfg, job.text, 400, false, nullptr, nullptr, nullptr);
                if (ydRes.error.isEmpty() && !ydRes.translatedText.trimmed().isEmpty()) {
                    out = ydRes;
                    return true;
                }
                return false;
            };

            const bool youdaoUnsupportedPair =
                (job.cfg.provider == QLatin1String("youdao_free")) &&
                translator_util::mapYoudaoMobileType(job.text, target).isEmpty();
            if (youdaoUnsupportedPair) {
                if (!tryMyMemoryFallback()) {
                    out.error = QStringLiteral("有道免费翻译暂不支持当前语种方向，且备用免密钥接口暂不可用");
                }
            } else if (job.cfg.provider == QLatin1String("youdao_free")) {
                out = translateChunkedAligned(job.cfg, job.text, 400, false, nullptr, nullptr, nullptr);
                if (!stop.load() && !out.error.isEmpty()) {
                    if (!tryMyMemoryFallback()) {
                        out.error += QStringLiteral("（已尝试自动切换备用免密钥通道，同样暂不可用）");
                    }
                }
            } else if (job.cfg.provider == QLatin1String("google_free")) {
                BuiltHttpRequest firstBuilt;
                int firstStatus = 0;
                QString firstTransportErr;
                out = translateChunkedAligned(
                    job.cfg, job.text, 1200, false, &firstBuilt, &firstStatus, &firstTransportErr);
                if (!stop.load() &&
                    translator_util::shouldFallbackGoogleFreeToMyMemory(
                        job.cfg, firstBuilt, firstStatus, firstTransportErr, out)) {
                    if (!tryYoudaoFallback() && !tryMyMemoryFallback() && !out.error.isEmpty()) {
                        out.error += QStringLiteral("（已尝试自动切换有道与 MyMemory 备用通道，同样暂不可用）");
                    }
                }
            } else {
                BuiltHttpRequest built = translator_util::buildTranslateRequest(
                    job.cfg, job.text, job.targetOverride);
                if (!built.error.isEmpty()) {
                    out.error = built.error;
                } else {
                    const win_http::HttpResponse http = dispatchHttp(built, job.cfg.timeoutSec);
                    const QString transportErr = QString::fromUtf8(http.error.c_str());
                    if (!http.error.empty()) {
                        out.error = transportErr;
                    } else {
                        out = translator_util::parseTranslateResponse(
                            job.cfg,
                            http.statusCode,
                            QByteArray(http.body.data(), static_cast<int>(http.body.size())));
                    }
                }
            }

            if (!stop.load()) {
                emit owner->translateFinished(job.reqId, out);
            }
        }
    }
};

TranslateService::TranslateService(QObject* parent) : QObject(parent) {
    qRegisterMetaType<TranslateResult>("TranslateResult");
    m_impl = std::make_unique<Impl>(this);
}

TranslateService::~TranslateService() = default;

quint64 TranslateService::translateAsync(
    const TranslateConfig& cfg,
    const QString& text,
    const QString& targetLangOverride) {
    const quint64 id = m_nextId.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->queue.push_back({id, cfg, text, targetLangOverride});
    }
    m_impl->cv.notify_one();
    return id;
}
