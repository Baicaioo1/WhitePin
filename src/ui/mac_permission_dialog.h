#pragma once

#include <QDialog>

class QLabel;
class QPushButton;
class QTimer;

class MacPermissionDialog : public QDialog {
    Q_OBJECT

public:
    explicit MacPermissionDialog(QWidget* parent = nullptr);

public slots:
    void refreshStatus();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    QLabel* m_srStatusLabel = nullptr;
    QLabel* m_axStatusLabel = nullptr;
    QLabel* m_tipLabel = nullptr;
    QPushButton* m_srReqBtn = nullptr;
    QPushButton* m_axReqBtn = nullptr;
    QPushButton* m_resetBtn = nullptr;
    QTimer* m_pollTimer = nullptr;
    bool m_styled = false;
};
