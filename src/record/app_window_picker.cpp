#include "record/app_window_picker.h"

#include "platform/win_window_style.h"
#include "ui/icon_factory.h"
#include "ui/theme.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>
#include <algorithm>

namespace {

QWidget* buildWindowRowWidget(const AppWindowInfo& info, QWidget* parent) {
    auto* row = new QWidget(parent);
    row->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    auto* lay = new QHBoxLayout(row);
    lay->setContentsMargins(10, 7, 10, 7);
    lay->setSpacing(10);

    auto* iconLbl = new QLabel(row);
    iconLbl->setFixedSize(32, 32);
    iconLbl->setAlignment(Qt::AlignCenter);
    if (!info.appIcon.isNull()) {
        iconLbl->setPixmap(info.appIcon.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        iconLbl->setPixmap(makeIconPixmap(IconId::Rect, theme::kAccent, 22));
    }
    lay->addWidget(iconLbl);

    auto* textCol = new QVBoxLayout();
    textCol->setContentsMargins(0, 0, 0, 0);
    textCol->setSpacing(2);

    auto* appLbl = new QLabel(info.appName.isEmpty() ? QStringLiteral("未知应用") : info.appName, row);
    appLbl->setStyleSheet(QStringLiteral("color: #F4F6FC; font-size: 13px; font-weight: 600; background: transparent;"));
    textCol->addWidget(appLbl);

    const QString rawTitle = info.windowTitle.isEmpty() ? QStringLiteral("无标题窗口") : info.windowTitle;
    auto* titleLbl = new QLabel(rawTitle, row);
    titleLbl->setStyleSheet(QStringLiteral("color: #9AA3B5; font-size: 11.5px; background: transparent;"));
    titleLbl->setMaximumWidth(320);
    titleLbl->setToolTip(rawTitle);
    textCol->addWidget(titleLbl);
    lay->addLayout(textCol, 1);

    auto* metaCol = new QHBoxLayout();
    metaCol->setContentsMargins(0, 0, 0, 0);
    metaCol->setSpacing(6);
    if (info.minimized) {
        auto* badge = new QLabel(QStringLiteral("最小化 / 后台"), row);
        badge->setStyleSheet(QStringLiteral(
            "color: #FFD180; background: rgba(255, 179, 64, 34); border: 1px solid rgba(255, 179, 64, 72);"
            "border-radius: 9px; padding: 2px 7px; font-size: 10.5px; font-weight: 600;"));
        metaCol->addWidget(badge);
    }
    const QRect sz = info.logicalRect.isEmpty() ? info.physicalRect : info.logicalRect;
    auto* sizeLbl = new QLabel(QStringLiteral("%1 × %2").arg(sz.width()).arg(sz.height()), row);
    sizeLbl->setStyleSheet(QStringLiteral("color: #7F889B; font-family: '%1'; font-size: 11px; background: transparent;")
                               .arg(theme::monoFontFamily()));
    metaCol->addWidget(sizeLbl);
    lay->addLayout(metaCol);

    return row;
}

}  // namespace

AppWindowPickerDialog::AppWindowPickerDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("选择要录制的 App 窗口"));
    setWindowFlags(Qt::Dialog | Qt::WindowStaysOnTopHint | Qt::WindowCloseButtonHint);
    resize(560, 460);
    setMinimumSize(460, 360);
    prepareLiquidGlassDialog(this);
    setStyleSheet(theme::darkDialogQss() + QStringLiteral(
        "QListWidget { background: rgba(18, 18, 22, 118); border: 1px solid rgba(255, 255, 255, 24); border-radius: 8px; outline: none; }"
        "QListWidget::item { border-radius: 6px; margin: 2px 4px; padding: 0px; }"
        "QListWidget::item:hover { background: rgba(255, 255, 255, 18); }"
        "QListWidget::item:selected { background: rgba(10, 132, 255, 88); border: 1px solid rgba(100, 180, 255, 120); }"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(12);

    auto* hdr = new QHBoxLayout();
    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto* titleLbl = new QLabel(QStringLiteral("选择要录制的 App 窗口"), this);
    titleLbl->setStyleSheet(QStringLiteral("color: #F5F7FC; font-size: 15px; font-weight: 600;"));
    auto* subLbl = new QLabel(QStringLiteral("列出当前系统已开启的应用窗口，选中后将自动唤出前置并开始录制"), this);
    subLbl->setStyleSheet(QStringLiteral("color: #9AA3B5; font-size: 12px;"));
    titleCol->addWidget(titleLbl);
    titleCol->addWidget(subLbl);
    hdr->addLayout(titleCol, 1);

    auto* refreshBtn = new QPushButton(QStringLiteral("刷新"), this);
    refreshBtn->setFixedHeight(28);
    connect(refreshBtn, &QPushButton::clicked, this, &AppWindowPickerDialog::refreshWindows);
    hdr->addWidget(refreshBtn);
    root->addLayout(hdr);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setFixedHeight(32);
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索应用名称或窗口标题..."));
    connect(m_searchEdit, &QLineEdit::textChanged, this, &AppWindowPickerDialog::rebuildList);
    root->addWidget(m_searchEdit);

    m_list = new QListWidget(this);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        m_startBtn->setEnabled(row >= 0 && row < static_cast<int>(m_visibleIndices.size()));
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) {
        acceptSelected();
    });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem*) {
        acceptSelected();
    });
    root->addWidget(m_list, 1);

    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);
    footer->addStretch(1);
    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    cancelBtn->setFixedHeight(30);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    m_startBtn = new QPushButton(QStringLiteral("唤出并录制"), this);
    m_startBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_startBtn->setFixedHeight(30);
    m_startBtn->setDefault(true);
    m_startBtn->setEnabled(false);
    connect(m_startBtn, &QPushButton::clicked, this, &AppWindowPickerDialog::acceptSelected);
    footer->addWidget(cancelBtn);
    footer->addWidget(m_startBtn);
    root->addLayout(footer);

    refreshWindows();
}

void AppWindowPickerDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!m_styled) {
        m_styled = true;
        applyLiquidGlassBackdrop(this, true);
    }
    activateAppForDialog(this);
    m_searchEdit->setFocus();
}

void AppWindowPickerDialog::refreshWindows() {
    m_allWindows = listRecordableAppWindows(static_cast<uint32_t>(QCoreApplication::applicationPid()));
    rebuildList();
}

void AppWindowPickerDialog::setWindowsForTesting(const std::vector<AppWindowInfo>& windows) {
    m_allWindows = windows;
    rebuildList();
}

void AppWindowPickerDialog::setFilterText(const QString& text) {
    if (m_searchEdit) {
        m_searchEdit->setText(text);
    }
}

int AppWindowPickerDialog::visibleWindowCount() const {
    return static_cast<int>(m_visibleIndices.size());
}

AppWindowInfo AppWindowPickerDialog::selectedWindow() const {
    const int row = m_list ? m_list->currentRow() : -1;
    if (row < 0 || row >= static_cast<int>(m_visibleIndices.size())) {
        return {};
    }
    return m_allWindows[static_cast<size_t>(m_visibleIndices[static_cast<size_t>(row)])];
}

void AppWindowPickerDialog::rebuildList() {
    const QString filter = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    m_list->clear();
    m_visibleIndices.clear();

    for (size_t i = 0; i < m_allWindows.size(); ++i) {
        const AppWindowInfo& wi = m_allWindows[i];
        if (!filter.isEmpty()) {
            const bool matchApp = wi.appName.contains(filter, Qt::CaseInsensitive);
            const bool matchTitle = wi.windowTitle.contains(filter, Qt::CaseInsensitive);
            if (!matchApp && !matchTitle) continue;
        }
        m_visibleIndices.push_back(static_cast<int>(i));

        auto* item = new QListWidgetItem(m_list);
        item->setSizeHint(QSize(0, 50));
        m_list->addItem(item);
        m_list->setItemWidget(item, buildWindowRowWidget(wi, m_list));
    }

    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
        m_startBtn->setEnabled(true);
    } else {
        m_startBtn->setEnabled(false);
    }
}

void AppWindowPickerDialog::acceptSelected() {
    const AppWindowInfo chosen = selectedWindow();
    if (chosen.windowId == 0) return;
    emit windowSelected(chosen);
    accept();
}
