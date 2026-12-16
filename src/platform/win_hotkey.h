#pragma once

#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QObject>
#include <QString>

class WinHotkeyManager : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    explicit WinHotkeyManager(QObject* parent = nullptr);
    ~WinHotkeyManager() override;

    bool registerHotkey(const QString& actionId, const QString& keySequence, QString* errorOut = nullptr);
    void unregisterAll();

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

    static bool parseKeySequence(const QString& seq, unsigned int* modsOut, unsigned int* vkOut);

signals:
    void hotkeyTriggered(const QString& actionId);

private:
    struct Entry {
        int id = 0;
        QString actionId;
    };

    int m_nextId = 1;
    QHash<int, QString> m_idToAction;
    bool m_filterInstalled = false;
};
