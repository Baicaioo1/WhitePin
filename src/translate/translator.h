#pragma once

#include "app/settings.h"

#include <QByteArray>
#include <QJsonValue>
#include <QMetaType>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <memory>

struct TranslateProviderPreset {
    QString id;
    QString displayName;
    QString defaultUrl;
    QStringList models;
    bool needsKey = true;
    bool needsUrl = true;
    bool supportsModel = true;
    bool supportsPrompt = true;
    bool needsAppId = false;
    bool isCustom = false;
    QString hint;
};

struct TranslateConfig {
    QString provider = QStringLiteral("google_free");
    QString serviceName;
    QString apiUrl;
    QString apiKey;
    QString model = QStringLiteral("gemini-3.8-flash");
    QString appId;
    QString targetLang = QStringLiteral("zh-CN");
    double temperature = 0.2;
    double topP = 1.0;
    int maxTokens = 0;
    QString thinkingLevel;
    int timeoutSec = 25;
    int maxRps = 10;
    QString promptPreset = QStringLiteral("general");
    QString systemPrompt;
    QString userPrompt;
    QString customPrompt;
    QString extraBody;
    QString extraHeaders;
    QString customBody;
    QString customResultPath;
    QString customAuthHeader;

    static TranslateConfig fromSettings(const AppSettings& s);
};

struct TranslateResult {
    QString translatedText;
    QString error;
    int httpStatus = 0;
};

Q_DECLARE_METATYPE(TranslateResult)

struct BuiltHttpRequest {
    QString method = QStringLiteral("POST");
    QString url;
    QByteArray body;
    QString contentType;
    QVector<QPair<QString, QString>> headers;
    QString error;
};

namespace translator_util {

QVector<TranslateProviderPreset> providerPresets();
const TranslateProviderPreset* findProviderPreset(const QString& id);
bool isOpenAiStyleProvider(const QString& id);
bool isLlmProvider(const QString& id);

QVector<QPair<QString, QString>> promptPresets();
QString defaultSystemPromptForPreset(const QString& presetId);
QString defaultUserPromptTemplate();
QString defaultExtraBodyTemplate(const QString& providerId, const QString& model = QString());
QString resolvedSystemPrompt(const TranslateConfig& cfg, const QString& targetLang);
QString resolvedUserPrompt(const TranslateConfig& cfg, const QString& text, const QString& targetLang);

QString targetLanguageName(const QString& code);
QVector<QPair<QString, QString>> supportedTargetLanguages();
QString extractJsonPath(const QJsonValue& root, const QString& dotPath);

QString mapYoudaoMobileType(const QString& text, const QString& targetLang);
QString decodeHtmlEntities(const QString& htmlText);
QStringList splitLongLineByPunctuation(const QString& line, int maxChars);
QVector<QStringList> splitLinesIntoCharChunks(const QString& text, int maxCharsPerChunk);
QVector<BuiltHttpRequest> buildYoudaoChunkRequests(
    const QString& text,
    const QString& targetLang,
    int maxChars = 400);

BuiltHttpRequest buildTranslateRequest(
    const TranslateConfig& cfg,
    const QString& text,
    const QString& targetLangOverride = QString(),
    const QString& fixedSaltOrTokenForTest = QString());

QVector<BuiltHttpRequest> buildMyMemoryFallbackRequests(
    const QString& text,
    const QString& targetLang);

TranslateResult parseMyMemoryResponse(
    int httpStatus,
    const QByteArray& rawBody);

bool shouldFallbackGoogleFreeToMyMemory(
    const TranslateConfig& cfg,
    const BuiltHttpRequest& primaryReq,
    int httpStatus,
    const QString& transportError,
    const TranslateResult& parsed);

TranslateResult parseTranslateResponse(
    const TranslateConfig& cfg,
    int httpStatus,
    const QByteArray& rawBody);

}  // namespace translator_util

class TranslateService : public QObject {
    Q_OBJECT

public:
    explicit TranslateService(QObject* parent = nullptr);
    ~TranslateService() override;

    quint64 translateAsync(
        const TranslateConfig& cfg,
        const QString& text,
        const QString& targetLangOverride = QString());

signals:
    void translateFinished(quint64 reqId, const TranslateResult& result);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::atomic<quint64> m_nextId{1};
};
