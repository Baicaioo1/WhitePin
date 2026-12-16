#pragma once

#include <QImage>
#include <QMetaType>
#include <QObject>
#include <QRectF>
#include <QString>
#include <QVector>
#include <atomic>
#include <memory>

struct OcrQtWord {
    QString text;
    QRectF rect;  // In source image physical pixel coordinates
};

struct OcrQtLine {
    QString text;
    QRectF rect;
    QVector<OcrQtWord> words;
};

struct OcrQtResult {
    QString fullText;
    QVector<OcrQtLine> lines;
    QString language;
    QString error;
};

Q_DECLARE_METATYPE(OcrQtResult)

class OcrService : public QObject {
    Q_OBJECT

public:
    explicit OcrService(QObject* parent = nullptr);
    ~OcrService() override;

    quint64 recognizeAsync(const QImage& image, const QString& langTag = QStringLiteral("auto"));
    static QVector<QPair<QString, QString>> availableLanguages();

signals:
    void ocrFinished(quint64 reqId, const OcrQtResult& result);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::atomic<quint64> m_nextId{1};
};
