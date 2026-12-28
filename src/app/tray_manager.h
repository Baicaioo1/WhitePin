#pragma once

#include "app/settings.h"
#include "record/record_types.h"

#include <QObject>
#include <QSystemTrayIcon>

class QAction;
class QMenu;

class TrayManager : public QObject {
    Q_OBJECT

public:
    explicit TrayManager(QObject* parent = nullptr);
    ~TrayManager() override;

    void show();
    void updateLabels(const AppSettings& s);
    void showMessage(const QString& title, const QString& text, bool warning = false);
    QMenu* menu() const { return m_menu; }

signals:
    void captureRequested();
    void translateCaptureRequested();
    void scrollCaptureRequested();
    void recordRequested(RecordMode mode = RecordMode::Region);
    void gifRecordRequested();
    void translateClipboardRequested();
    void pinClipboardRequested();
    void toggleAllPinsRequested();
    void disableClickThroughRequested();
    void closeAllPinsRequested();
    void macPermissionsRequested();
    void elevateRestartRequested();
    void checkUpdatesRequested();
    void settingsRequested();
    void quitRequested();

private:
    QSystemTrayIcon* m_tray = nullptr;
    QMenu* m_menu = nullptr;
    QAction* m_actCapture = nullptr;
    QAction* m_actTranslateCapture = nullptr;
    QAction* m_actPin = nullptr;
    QAction* m_actToggle = nullptr;
    QAction* m_actDisableCt = nullptr;
    QAction* m_actSettings = nullptr;
};
