#pragma once

#include "platform/win_window_detector.h"

#include <QDialog>
#include <vector>

class QLineEdit;
class QListWidget;
class QPushButton;

class AppWindowPickerDialog : public QDialog {
    Q_OBJECT

public:
    explicit AppWindowPickerDialog(QWidget* parent = nullptr);

    void refreshWindows();
    void setWindowsForTesting(const std::vector<AppWindowInfo>& windows);
    void setFilterText(const QString& text);
    int visibleWindowCount() const;
    AppWindowInfo selectedWindow() const;

signals:
    void windowSelected(const AppWindowInfo& info);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void rebuildList();
    void acceptSelected();

    std::vector<AppWindowInfo> m_allWindows;
    std::vector<int> m_visibleIndices;
    QLineEdit* m_searchEdit = nullptr;
    QListWidget* m_list = nullptr;
    QPushButton* m_startBtn = nullptr;
    bool m_styled = false;
};
