#pragma once

#include "app/settings.h"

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

signals:
    void captureRequested();
    void scrollCaptureRequested();
    void recordRequested();
    void translateClipboardRequested();
    void pinClipboardRequested();
    void toggleAllPinsRequested();
    void disableClickThroughRequested();
    void closeAllPinsRequested();
    void checkUpdatesRequested();
    void settingsRequested();
    void quitRequested();

private:
    QSystemTrayIcon* m_tray = nullptr;
    QMenu* m_menu = nullptr;
    QAction* m_actCapture = nullptr;
    QAction* m_actPin = nullptr;
    QAction* m_actToggle = nullptr;
    QAction* m_actDisableCt = nullptr;
};
