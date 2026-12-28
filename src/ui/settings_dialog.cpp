#include "ui/settings_dialog.h"

#include "app/updater.h"
#include "ocr/ocr_worker.h"
#include "platform/platform_permissions.h"
#include "platform/win_window_style.h"
#include "translate/translator.h"
#include "ui/icon_factory.h"
#include "ui/mac_controls.h"
#include "ui/theme.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace {

constexpr int kControlHeight = 34;
constexpr int kRowMinHeight = 52;

QKeySequenceEdit* makeHotkeyEdit(QWidget* parent) {
    auto* ed = new QKeySequenceEdit(parent);
    ed->setMaximumSequenceLength(1);
    ed->setFixedHeight(kControlHeight);
    ed->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return ed;
}

void configureCombo(QComboBox* combo) {
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(14);
    combo->setFixedHeight(kControlHeight);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    theme::polishDarkCombo(combo);
}

QWidget* makeSettingRow(const QString& title, QWidget* control, QWidget* parent, int minH = kRowMinHeight) {
    auto* row = new QWidget(parent);
    row->setObjectName(QStringLiteral("SettingRow"));
    row->setMinimumHeight(minH);
    auto* lay = new QHBoxLayout(row);
    lay->setContentsMargins(18, 8, 18, 8);
    lay->setSpacing(14);
    auto* lbl = new QLabel(title, row);
    lbl->setFixedWidth(156);
    lbl->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    lbl->setStyleSheet(QStringLiteral("color: #ECF2FC; font-size: 14px;"));
    lay->addWidget(lbl);
    lay->addWidget(control, 1);
    return row;
}

QWidget* makeConditionalRow(const QString& title, QWidget* control, QWidget* parent, int minH = kRowMinHeight) {
    auto* wrap = new QWidget(parent);
    wrap->setObjectName(QStringLiteral("SettingConditionalRow"));
    auto* lay = new QVBoxLayout(wrap);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(makeHairline(wrap));
    lay->addWidget(makeSettingRow(title, control, wrap, minH));
    return wrap;
}

QWidget* makeSwitchWrap(MacSwitch* sw, QWidget* parent) {
    auto* wrap = new QWidget(parent);
    auto* lay = new QHBoxLayout(wrap);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addStretch(1);
    lay->addWidget(sw);
    return wrap;
}

QLabel* makePageTitle(const QString& text, QWidget* parent) {
    auto* lbl = new QLabel(text, parent);
    lbl->setMinimumHeight(30);
    lbl->setStyleSheet(QStringLiteral("color: #F5F8FF; font-size: 19px; font-weight: 700; padding-bottom: 2px;"));
    return lbl;
}

QLabel* makeHintLabel(const QString& text, QWidget* parent) {
    auto* lbl = new QLabel(text, parent);
    lbl->setStyleSheet(QStringLiteral("color: #9CA2B2; font-size: 12.5px; padding: 2px 4px 4px 4px;"));
    lbl->setWordWrap(true);
    lbl->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    return lbl;
}

QWidget* makeSectionPage(QVBoxLayout** layOut) {
    auto* page = new QWidget();
    auto* lay = new QVBoxLayout(page);
    lay->setSizeConstraint(QLayout::SetMinimumSize);
    lay->setContentsMargins(0, 0, 10, 14);
    lay->setSpacing(12);
    *layOut = lay;
    return page;
}

bool isKnownPresetUrl(const QString& url) {
    const QString u = url.trimmed();
    if (u.isEmpty()) return true;
    for (const auto& preset : translator_util::providerPresets()) {
        if (!preset.defaultUrl.isEmpty() && u == preset.defaultUrl) {
            return true;
        }
    }
    return false;
}

QString majorCategoryTitle(int idx) {
    switch (idx) {
        case 0:  return QStringLiteral("常规设置");
        case 1:  return QStringLiteral("翻译引擎");
        case 2:  return QStringLiteral("录屏与保存");
        case 3:  return QStringLiteral("软件更新");
        default: return QStringLiteral("设置分类");
    }
}

}  // namespace

SettingsDialog::SettingsDialog(
    const AppSettings& current,
    TranslateService* translateService,
    QWidget* parent)
    : QDialog(parent), m_translateService(translateService) {
    setWindowTitle(QStringLiteral("WhitePin 偏好设置"));
    setWindowIcon(QIcon(QStringLiteral(":/app_icon.png")));
    resize(800, 480);
    setMinimumSize(740, 360);
    prepareLiquidGlassDialog(this);
    setStyleSheet(theme::darkDialogQss());

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // =========================================================================
    // Top Border Bar: Brand + Major Category Liquid Glass Segmented Bar
    // =========================================================================
    auto* topBar = new QFrame(this);
    m_topBar = topBar;
    topBar->setObjectName(QStringLiteral("SettingsTopBar"));
    topBar->setFixedHeight(58);
    auto* topLay = new QHBoxLayout(topBar);
    topLay->setContentsMargins(18, 8, 18, 8);
    topLay->setSpacing(14);

    auto* brandRow = new QHBoxLayout();
    brandRow->setContentsMargins(0, 0, 0, 0);
    brandRow->setSpacing(10);
    auto* iconLbl = new QLabel(topBar);
    iconLbl->setFixedSize(30, 30);
    const QPixmap appPm(QStringLiteral(":/app_icon.png"));
    if (!appPm.isNull()) {
        QPixmap hiRes = appPm.scaled(90, 90, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        hiRes.setDevicePixelRatio(3.0);
        iconLbl->setPixmap(hiRes);
    }
    auto* brandTitle = new QLabel(QStringLiteral("WhitePin"), topBar);
    brandTitle->setStyleSheet(QStringLiteral("color: #F5F8FF; font-size: 16px; font-weight: 700;"));
    brandRow->addWidget(iconLbl, 0, Qt::AlignVCenter);
    brandRow->addWidget(brandTitle, 0, Qt::AlignVCenter);
    topLay->addLayout(brandRow);
    topLay->addStretch(1);

    m_topCategoryBar = new LiquidSegmentedBar(topBar);
    m_topCategoryBar->setObjectName(QStringLiteral("MajorCategoryBar"));
    m_topCategoryBar->addTab(makeIcon(IconId::Settings, Qt::white, 15), QStringLiteral("常规设置"), 0);
    m_topCategoryBar->addTab(makeIcon(IconId::Translate, Qt::white, 15), QStringLiteral("翻译引擎"), 1);
    m_topCategoryBar->addTab(makeIcon(IconId::Record, Qt::white, 15), QStringLiteral("录屏与保存"), 2);
    m_topCategoryBar->addTab(makeIcon(IconId::Update, Qt::white, 15), QStringLiteral("软件更新"), 3);
    topLay->addWidget(m_topCategoryBar);
    topLay->addStretch(1);

    outer->addWidget(topBar);

    // =========================================================================
    // Lower Split: Left Sub-Category Sidebar + Right Detail Stack & Footer
    // =========================================================================
    auto* split = new QHBoxLayout();
    split->setContentsMargins(0, 0, 0, 0);
    split->setSpacing(0);

    auto* sidebarHost = new QWidget(this);
    sidebarHost->setObjectName(QStringLiteral("SidebarHost"));
    sidebarHost->setFixedWidth(178);
    auto* sideLay = new QVBoxLayout(sidebarHost);
    sideLay->setContentsMargins(0, 14, 0, 12);
    sideLay->setSpacing(8);

    m_subGroupTitle = new QLabel(QStringLiteral("常规设置"), sidebarHost);
    m_subGroupTitle->setStyleSheet(QStringLiteral(
        "color: #9A9CA8; font-size: 12.5px; font-weight: 700; padding: 0 18px 2px 18px;"));
    sideLay->addWidget(m_subGroupTitle);

    m_subSidebar = new QListWidget(sidebarHost);
    m_subSidebar->setObjectName(QStringLiteral("MacSubSidebar"));
    m_subSidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_subSidebar->setIconSize(QSize(16, 16));
    m_subSidebar->setSpacing(3);
    sideLay->addWidget(m_subSidebar, 1);

    auto* rightPane = new QWidget(this);
    m_rightPane = rightPane;
    auto* rightLay = new QVBoxLayout(rightPane);
    rightLay->setContentsMargins(18, 14, 18, 12);
    rightLay->setSpacing(10);

    m_stack = new QStackedWidget(rightPane);

    auto wrapScrollPage = [&](QWidget* innerPage) {
        auto* area = new QScrollArea(m_stack);
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setWidget(innerPage);
        return area;
    };

    // --- Stack 0: 常规设置 / 全局快捷键 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("全局快捷键"), page));

        QFrame* hkCard = makeMacCard(page);
        auto* hkCardLay = new QVBoxLayout(hkCard);
        hkCardLay->setContentsMargins(0, 4, 0, 4);
        hkCardLay->setSpacing(0);

        m_hkCapture = makeHotkeyEdit(hkCard);
        m_hkTranslateCapture = makeHotkeyEdit(hkCard);
        m_hkPin = makeHotkeyEdit(hkCard);
        m_hkTogglePins = makeHotkeyEdit(hkCard);
        m_hkDisableCt = makeHotkeyEdit(hkCard);

        auto makeHkWrap = [&](QKeySequenceEdit* ed) {
            auto* w = new QWidget(hkCard);
            auto* hl = new QHBoxLayout(w);
            hl->setContentsMargins(0, 0, 0, 0);
            hl->setSpacing(6);
            hl->addWidget(ed, 1);
            auto* clr = new QPushButton(QStringLiteral("清除"), w);
            clr->setFixedSize(68, kControlHeight);
            connect(clr, &QPushButton::clicked, ed, &QKeySequenceEdit::clear);
            hl->addWidget(clr);
            return w;
        };

        hkCardLay->addWidget(makeSettingRow(QStringLiteral("智能截图"), makeHkWrap(m_hkCapture), hkCard));
        hkCardLay->addWidget(makeHairline(hkCard));
        hkCardLay->addWidget(makeSettingRow(QStringLiteral("翻译截图"), makeHkWrap(m_hkTranslateCapture), hkCard));
        hkCardLay->addWidget(makeHairline(hkCard));
        hkCardLay->addWidget(makeSettingRow(QStringLiteral("剪贴板贴图"), makeHkWrap(m_hkPin), hkCard));
        hkCardLay->addWidget(makeHairline(hkCard));
        hkCardLay->addWidget(makeSettingRow(QStringLiteral("显隐全部贴图"), makeHkWrap(m_hkTogglePins), hkCard));
        hkCardLay->addWidget(makeHairline(hkCard));
        hkCardLay->addWidget(makeSettingRow(QStringLiteral("解除鼠标穿透"), makeHkWrap(m_hkDisableCt), hkCard));
        lay->addWidget(hkCard);
        lay->addWidget(makeHintLabel(QStringLiteral("提示：修改快捷键并点击“保存设置”后立即全局生效；若与其他应用冲突将在托盘提醒。"), page));
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 1: 常规设置 / 截图与贴图 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("截图与贴图"), page));

        QFrame* appearCard = makeMacCard(page);
        auto* appearLay = new QVBoxLayout(appearCard);
        appearLay->setContentsMargins(0, 4, 0, 4);
        appearLay->setSpacing(0);

        auto* cornerWrap = new QWidget(appearCard);
        auto* cornerLay = new QHBoxLayout(cornerWrap);
        cornerLay->setContentsMargins(0, 0, 0, 0);
        cornerLay->setSpacing(10);
        m_cornerRadiusSlider = new QSlider(Qt::Horizontal, cornerWrap);
        m_cornerRadiusSlider->setRange(0, 48);
        m_cornerRadiusSlider->setSingleStep(2);
        m_cornerRadiusSlider->setPageStep(4);
        m_cornerRadiusSpin = new QSpinBox(cornerWrap);
        m_cornerRadiusSpin->setRange(0, 48);
        m_cornerRadiusSpin->setSuffix(QStringLiteral(" px"));
        m_cornerRadiusSpin->setFixedSize(96, kControlHeight);
        connect(m_cornerRadiusSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cornerRadiusSpin->value() != val) {
                const QSignalBlocker b(m_cornerRadiusSpin);
                m_cornerRadiusSpin->setValue(val);
            }
        });
        connect(m_cornerRadiusSpin, &QSpinBox::valueChanged, this, [this](int val) {
            if (m_cornerRadiusSlider->value() != val) {
                const QSignalBlocker b(m_cornerRadiusSlider);
                m_cornerRadiusSlider->setValue(val);
            }
        });
        cornerLay->addWidget(m_cornerRadiusSlider, 1);
        cornerLay->addWidget(m_cornerRadiusSpin);
        appearLay->addWidget(makeSettingRow(QStringLiteral("截图圆角半径"), cornerWrap, appearCard));
        lay->addWidget(appearCard);
        lay->addWidget(makeHintLabel(QStringLiteral("0 px 为直角；PNG / 剪贴板 / 桌面贴图保留透明圆角，JPG / BMP 保存时自动填充白底。"), page));

        QFrame* pinCard = makeMacCard(page);
        auto* pinLay = new QVBoxLayout(pinCard);
        pinLay->setContentsMargins(0, 4, 0, 4);
        pinLay->setSpacing(0);
        m_doubleClickCombo = new QComboBox(pinCard);
        configureCombo(m_doubleClickCombo);
        m_doubleClickCombo->addItem(QStringLiteral("关闭贴图"), QStringLiteral("close"));
        m_doubleClickCombo->addItem(QStringLiteral("切换缩略图模式"), QStringLiteral("thumbnail"));

        m_ocrLangCombo = new QComboBox(pinCard);
        configureCombo(m_ocrLangCombo);
        for (const auto& pair : OcrService::availableLanguages()) {
            m_ocrLangCombo->addItem(pair.second, pair.first);
        }
        pinLay->addWidget(makeSettingRow(QStringLiteral("双击贴图行为"), m_doubleClickCombo, pinCard));
        pinLay->addWidget(makeHairline(pinCard));
        pinLay->addWidget(makeSettingRow(QStringLiteral("离线 OCR 语言"), m_ocrLangCombo, pinCard));
        lay->addWidget(pinCard);
        lay->addWidget(makeHintLabel(QStringLiteral("选区后移动鼠标至选区外可继续智能识别其他窗口或控件（单击切换、Tab/滚轮切换层级、拖拽重绘）。"), page));
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 2: 常规设置 / 启动与权限 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("启动与权限"), page));

        QFrame* autoCard = makeMacCard(page);
        auto* autoLay = new QVBoxLayout(autoCard);
        autoLay->setContentsMargins(0, 4, 0, 4);
        autoLay->setSpacing(0);

        m_autostartSwitch = new MacSwitch(autoCard);
        m_autostartSwitch->setObjectName(QStringLiteral("AutostartSwitch"));
        autoLay->addWidget(makeSettingRow(QStringLiteral("开机自动启动"), makeSwitchWrap(m_autostartSwitch, autoCard), autoCard));

        m_autostartElevatedSwitch = new MacSwitch(autoCard);
        m_autostartElevatedRow = makeConditionalRow(
            QStringLiteral("高权限自启 (免 UAC)"),
            makeSwitchWrap(m_autostartElevatedSwitch, autoCard),
            autoCard);
        autoLay->addWidget(m_autostartElevatedRow);
        connect(m_autostartSwitch, &QAbstractButton::toggled, this, [this](bool on) {
#ifdef Q_OS_WIN
            if (m_autostartElevatedRow) m_autostartElevatedRow->setEnabled(on);
#endif
            emit autostartToggled(on, m_autostartElevatedSwitch->isChecked());
        });
        connect(m_autostartElevatedSwitch, &QAbstractButton::toggled, this, [this](bool elev) {
            if (m_autostartSwitch->isChecked()) {
                emit autostartToggled(true, elev);
            }
        });
#ifndef Q_OS_WIN
        m_autostartElevatedRow->setVisible(false);
#endif
        lay->addWidget(autoCard);

        QFrame* privCard = makeMacCard(page);
        auto* privLay = new QVBoxLayout(privCard);
        privLay->setContentsMargins(0, 4, 0, 4);
        privLay->setSpacing(0);

        if (isMacPermissionFlowSupported()) {
            auto* permRowWrap = new QWidget(privCard);
            auto* permRowLay = new QHBoxLayout(permRowWrap);
            permRowLay->setContentsMargins(0, 0, 0, 0);
            permRowLay->setSpacing(8);
            m_macPermSummaryLabel = new QLabel(permRowWrap);
            m_macPermSummaryLabel->setStyleSheet(QStringLiteral("color: #AEB6C8; font-size: 12px;"));
            auto* openPermBtn = new QPushButton(QStringLiteral("检查与授权..."), permRowWrap);
            openPermBtn->setFixedHeight(kControlHeight);
            connect(openPermBtn, &QPushButton::clicked, this, &SettingsDialog::macPermissionsRequested);
            permRowLay->addWidget(m_macPermSummaryLabel, 1);
            permRowLay->addWidget(openPermBtn);
            privLay->addWidget(makeSettingRow(QStringLiteral("macOS 系统权限"), permRowWrap, privCard));
            lay->addWidget(privCard);
            lay->addWidget(makeHintLabel(
                QStringLiteral("macOS 端开机自启使用 LaunchAgents 交互会话（ProcessType=Interactive / Aqua），"
                               "启动后自动引导屏幕录制与辅助功能授权以确保截图、智能吸附与 60fps 录屏完整可用。"),
                page));
        } else {
            auto* privWrap = new QWidget(privCard);
            auto* privRowLay = new QHBoxLayout(privWrap);
            privRowLay->setContentsMargins(0, 0, 0, 0);
            privRowLay->setSpacing(8);
            m_privilegeStatusLabel = new QLabel(privWrap);
            m_elevateRestartBtn = new QPushButton(QStringLiteral("以管理员身份重启"), privWrap);
            m_elevateRestartBtn->setFixedHeight(kControlHeight);
            connect(m_elevateRestartBtn, &QPushButton::clicked, this, &SettingsDialog::elevateRestartRequested);
            privRowLay->addWidget(m_privilegeStatusLabel, 1);
            privRowLay->addWidget(m_elevateRestartBtn);
            privLay->addWidget(makeSettingRow(QStringLiteral("当前运行权限"), privWrap, privCard));
            lay->addWidget(privCard);
            lay->addWidget(makeHintLabel(
                QStringLiteral("开启“高权限自启”会注册 Windows 计划任务（HighestAvailable），开机免 UAC 直接高权限驻留，"
                               "可顺畅截取任务管理器/管理员终端等高权限窗口并避免长截图滚轮失效。若取消 UAC 授权将自动回退为普通自启。"),
                page));
            updatePrivilegeBadge();
        }
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 3: 翻译引擎 / 基础与接口 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("基础与接口"), page));

        QFrame* apiCard = makeMacCard(page);
        auto* apiCardLay = new QVBoxLayout(apiCard);
        apiCardLay->setContentsMargins(0, 4, 0, 4);
        apiCardLay->setSpacing(0);

        m_transDisplayCombo = new QComboBox(apiCard);
        configureCombo(m_transDisplayCombo);
        m_transDisplayCombo->addItem(QStringLiteral("原位覆盖翻译（选区直接覆盖译文）"), QStringLiteral("overlay"));
        m_transDisplayCombo->addItem(QStringLiteral("对照翻译（选区上方同排版译文）"), QStringLiteral("compare"));
        m_transDisplayCombo->addItem(QStringLiteral("独立对照弹窗（可编辑原文与译文）"), QStringLiteral("popup"));

        m_transProviderCombo = new QComboBox(apiCard);
        m_transProviderCombo->setObjectName(QStringLiteral("TransProviderCombo"));
        configureCombo(m_transProviderCombo);
        for (const auto& preset : translator_util::providerPresets()) {
            m_transProviderCombo->addItem(preset.displayName, preset.id);
        }
        connect(m_transProviderCombo, &QComboBox::currentIndexChanged, this, &SettingsDialog::onProviderChanged);

        m_transServiceNameEdit = new QLineEdit(apiCard);
        m_transServiceNameEdit->setFixedHeight(kControlHeight);
        m_transServiceNameEdit->setPlaceholderText(QStringLiteral("可选别名（例如：Gemini 3.0 Flash · 科研主力）"));

        m_transTargetCombo = new QComboBox(apiCard);
        configureCombo(m_transTargetCombo);
        for (const auto& pair : translator_util::supportedTargetLanguages()) {
            m_transTargetCombo->addItem(pair.second, pair.first);
        }

        m_transUrlEdit = new QLineEdit(apiCard);
        m_transUrlEdit->setFixedHeight(kControlHeight);
        m_transUrlEdit->setPlaceholderText(QStringLiteral("支持完整接口或 Base URL（如 https://openrouter.ai/api/v1）"));

        auto* keyWrap = new QWidget(apiCard);
        auto* keyLay = new QHBoxLayout(keyWrap);
        keyLay->setContentsMargins(0, 0, 0, 0);
        keyLay->setSpacing(6);
        m_transKeyEdit = new QLineEdit(keyWrap);
        m_transKeyEdit->setFixedHeight(kControlHeight);
        m_transKeyEdit->setEchoMode(QLineEdit::Password);
        m_transKeyEdit->setPlaceholderText(QStringLiteral("填入 API Key（Ollama / DeepLX 可留空）"));
        m_transKeyShowBtn = new QPushButton(QStringLiteral("显示"), keyWrap);
        m_transKeyShowBtn->setCheckable(true);
        m_transKeyShowBtn->setFixedSize(68, kControlHeight);
        connect(m_transKeyShowBtn, &QPushButton::toggled, this, [this](bool show) {
            m_transKeyEdit->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
            m_transKeyShowBtn->setText(show ? QStringLiteral("隐藏") : QStringLiteral("显示"));
        });
        keyLay->addWidget(m_transKeyEdit, 1);
        keyLay->addWidget(m_transKeyShowBtn);

        auto* modelWrap = new QWidget(apiCard);
        auto* modelLay = new QHBoxLayout(modelWrap);
        modelLay->setContentsMargins(0, 0, 0, 0);
        modelLay->setSpacing(6);
        m_transModelCombo = new QComboBox(modelWrap);
        m_transModelCombo->setEditable(true);
        configureCombo(m_transModelCombo);
        if (m_transModelCombo->lineEdit()) {
            m_transModelCombo->lineEdit()->setPlaceholderText(QStringLiteral("选择预设或直接输入模型名"));
        }
        m_transCustomModelEdit = new QLineEdit(modelWrap);
        m_transCustomModelEdit->setFixedHeight(kControlHeight);
        m_transCustomModelEdit->setPlaceholderText(QStringLiteral("输入自定义模型名称，如 gemini-3.0-flash"));
        m_transCustomModelEdit->setVisible(false);
        m_transCustomModelBtn = new QPushButton(QStringLiteral("自定义"), modelWrap);
        m_transCustomModelBtn->setCheckable(true);
        m_transCustomModelBtn->setFixedSize(72, kControlHeight);
        connect(m_transCustomModelBtn, &QPushButton::toggled, this, [this](bool custom) {
            if (custom && m_transCustomModelEdit->text().trimmed().isEmpty()) {
                m_transCustomModelEdit->setText(m_transModelCombo->currentText().trimmed());
            }
            m_transModelCombo->setVisible(!custom);
            m_transCustomModelEdit->setVisible(custom);
        });
        modelLay->addWidget(m_transModelCombo, 1);
        modelLay->addWidget(m_transCustomModelEdit, 1);
        modelLay->addWidget(m_transCustomModelBtn);

        m_transAppIdEdit = new QLineEdit(apiCard);
        m_transAppIdEdit->setFixedHeight(kControlHeight);
        m_transAppIdEdit->setPlaceholderText(QStringLiteral("百度翻译开放平台 APP ID"));

        m_transUrlRow = makeConditionalRow(QStringLiteral("API 接口地址"), m_transUrlEdit, apiCard);
        m_transKeyRow = makeConditionalRow(QStringLiteral("API Key / 密钥"), keyWrap, apiCard);
        m_transModelRow = makeConditionalRow(QStringLiteral("模型选择"), modelWrap, apiCard);
        m_transAppIdRow = makeConditionalRow(QStringLiteral("百度 AppID"), m_transAppIdEdit, apiCard);

        apiCardLay->addWidget(makeSettingRow(QStringLiteral("默认翻译方式"), m_transDisplayCombo, apiCard));
        apiCardLay->addWidget(makeHairline(apiCard));
        apiCardLay->addWidget(makeSettingRow(QStringLiteral("翻译引擎"), m_transProviderCombo, apiCard));
        apiCardLay->addWidget(makeHairline(apiCard));
        apiCardLay->addWidget(makeSettingRow(QStringLiteral("自定义服务名称"), m_transServiceNameEdit, apiCard));
        apiCardLay->addWidget(makeHairline(apiCard));
        apiCardLay->addWidget(makeSettingRow(QStringLiteral("默认目标语言"), m_transTargetCombo, apiCard));
        apiCardLay->addWidget(m_transUrlRow);
        apiCardLay->addWidget(m_transKeyRow);
        apiCardLay->addWidget(m_transModelRow);
        apiCardLay->addWidget(m_transAppIdRow);
        lay->addWidget(apiCard);

        m_transHintLabel = makeHintLabel(QString(), page);
        lay->addWidget(m_transHintLabel);

        auto* testRow = new QHBoxLayout();
        testRow->setSpacing(10);
        auto* testBtn = new QPushButton(QStringLiteral("测试翻译连接"), page);
        testBtn->setFixedHeight(kControlHeight);
        connect(testBtn, &QPushButton::clicked, this, &SettingsDialog::testTranslationConnection);
        m_transTestStatus = new QLabel(QStringLiteral("点击按钮可立即发送 \"Hello WhitePin\" 验证当前配置"), page);
        m_transTestStatus->setStyleSheet(QStringLiteral("color: #9CA2B2; font-size: 12.5px;"));
        m_transTestStatus->setWordWrap(true);
        testRow->addWidget(testBtn);
        testRow->addWidget(m_transTestStatus, 1);
        lay->addLayout(testRow);
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 4: 翻译引擎 / AI 模型参数 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("AI 模型参数"), page));

        m_aiInactiveNote = makeHintLabel(
            QStringLiteral("提示：当前选中的引擎为直连机器翻译；切换至 Gemini / OpenAI / DeepSeek / 通义 / Claude 等大模型引擎后以下参数生效。"),
            page);
        lay->addWidget(m_aiInactiveNote);

        QFrame* aiCard = makeMacCard(page);
        m_aiGroup = aiCard;
        auto* aiLay = new QVBoxLayout(aiCard);
        aiLay->setContentsMargins(0, 4, 0, 4);
        aiLay->setSpacing(0);

        m_transPromptCombo = new QComboBox(aiCard);
        m_transPromptCombo->setObjectName(QStringLiteral("TransPromptCombo"));
        configureCombo(m_transPromptCombo);
        for (const auto& pair : translator_util::promptPresets()) {
            m_transPromptCombo->addItem(pair.second, pair.first);
        }
        connect(m_transPromptCombo, &QComboBox::currentIndexChanged, this, [this]() {
            if (m_suppressProviderPreset) return;
            const QString presetId = m_transPromptCombo->currentData().toString();
            if (presetId != QLatin1String("custom") && m_transSystemPromptEdit) {
                m_transSystemPromptEdit->setPlainText(translator_util::defaultSystemPromptForPreset(presetId));
            }
        });

        m_transTempSpin = new QDoubleSpinBox(aiCard);
        m_transTempSpin->setRange(0.0, 2.0);
        m_transTempSpin->setSingleStep(0.1);
        m_transTempSpin->setDecimals(1);
        m_transTempSpin->setFixedHeight(kControlHeight);

        m_transTopPSpin = new QDoubleSpinBox(aiCard);
        m_transTopPSpin->setRange(0.0, 1.0);
        m_transTopPSpin->setSingleStep(0.05);
        m_transTopPSpin->setDecimals(2);
        m_transTopPSpin->setFixedHeight(kControlHeight);

        m_transMaxTokensSpin = new QSpinBox(aiCard);
        m_transMaxTokensSpin->setRange(0, 65536);
        m_transMaxTokensSpin->setSingleStep(256);
        m_transMaxTokensSpin->setSpecialValueText(QStringLiteral("模型默认 (0)"));
        m_transMaxTokensSpin->setFixedHeight(kControlHeight);

        m_transThinkingCombo = new QComboBox(aiCard);
        configureCombo(m_transThinkingCombo);
        m_transThinkingCombo->addItem(QStringLiteral("跟随模型默认"), QString());
        m_transThinkingCombo->addItem(QStringLiteral("关闭思考 (off / minimal)"), QStringLiteral("off"));
        m_transThinkingCombo->addItem(QStringLiteral("低推理深度 (low)"), QStringLiteral("low"));
        m_transThinkingCombo->addItem(QStringLiteral("中推理深度 (medium)"), QStringLiteral("medium"));
        m_transThinkingCombo->addItem(QStringLiteral("高推理深度 (high)"), QStringLiteral("high"));

        m_transTimeoutSpin = new QSpinBox(aiCard);
        m_transTimeoutSpin->setRange(5, 120);
        m_transTimeoutSpin->setSingleStep(5);
        m_transTimeoutSpin->setSuffix(QStringLiteral(" 秒"));
        m_transTimeoutSpin->setFixedHeight(kControlHeight);

        m_transMaxRpsSpin = new QSpinBox(aiCard);
        m_transMaxRpsSpin->setRange(1, 60);
        m_transMaxRpsSpin->setSingleStep(1);
        m_transMaxRpsSpin->setSuffix(QStringLiteral(" 次/秒"));
        m_transMaxRpsSpin->setFixedHeight(kControlHeight);

        auto makeMiniBtn = [](const QString& txt, QWidget* p) {
            auto* b = new QPushButton(txt, p);
            b->setProperty("miniBtn", true);
            b->setFixedHeight(26);
            b->setCursor(Qt::PointingHandCursor);
            return b;
        };

        auto* extraBodyWrap = new QWidget(aiCard);
        auto* extraBodyLay = new QVBoxLayout(extraBodyWrap);
        extraBodyLay->setContentsMargins(0, 0, 0, 0);
        extraBodyLay->setSpacing(4);
        auto* ebTop = new QHBoxLayout();
        ebTop->setContentsMargins(0, 0, 0, 0);
        ebTop->setSpacing(6);
        auto* ebHint = new QLabel(QStringLiteral("深度合并进官方请求体（如 thinkingConfig）"), extraBodyWrap);
        ebHint->setStyleSheet(QStringLiteral("color: #9CA2B2; font-size: 12px;"));
        auto* ebFillBtn = makeMiniBtn(QStringLiteral("填入示例"), extraBodyWrap);
        auto* ebClearBtn = makeMiniBtn(QStringLiteral("清空"), extraBodyWrap);
        connect(ebFillBtn, &QPushButton::clicked, this, [this]() {
            const QString p = m_transProviderCombo->currentData().toString();
            const QString m = m_transCustomModelBtn->isChecked()
                ? m_transCustomModelEdit->text().trimmed()
                : m_transModelCombo->currentText().trimmed();
            m_transExtraBodyEdit->setPlainText(translator_util::defaultExtraBodyTemplate(p, m));
        });
        connect(ebClearBtn, &QPushButton::clicked, this, [this]() { m_transExtraBodyEdit->clear(); });
        ebTop->addWidget(ebHint, 1);
        ebTop->addWidget(ebFillBtn);
        ebTop->addWidget(ebClearBtn);
        m_transExtraBodyEdit = new QPlainTextEdit(extraBodyWrap);
        m_transExtraBodyEdit->setFixedHeight(92);
        m_transExtraBodyEdit->setStyleSheet(QStringLiteral("font-family: Menlo, Consolas, \"Courier New\", monospace; font-size: 13px;"));
        extraBodyLay->addLayout(ebTop);
        extraBodyLay->addWidget(m_transExtraBodyEdit);

        auto* sysWrap = new QWidget(aiCard);
        auto* sysLay = new QVBoxLayout(sysWrap);
        sysLay->setContentsMargins(0, 0, 0, 0);
        sysLay->setSpacing(4);
        auto* sysTop = new QHBoxLayout();
        sysTop->setContentsMargins(0, 0, 0, 0);
        sysTop->setSpacing(6);
        auto* sysHint = new QLabel(QStringLiteral("变量：{{to}} / {{target_name}} / {{target}}"), sysWrap);
        sysHint->setStyleSheet(QStringLiteral("color: #9CA2B2; font-size: 12px;"));
        auto* sysResetBtn = makeMiniBtn(QStringLiteral("恢复角色默认"), sysWrap);
        connect(sysResetBtn, &QPushButton::clicked, this, [this]() {
            const QString presetId = m_transPromptCombo->currentData().toString();
            m_transSystemPromptEdit->setPlainText(translator_util::defaultSystemPromptForPreset(presetId));
        });
        sysTop->addWidget(sysHint, 1);
        sysTop->addWidget(sysResetBtn);
        m_transSystemPromptEdit = new QPlainTextEdit(sysWrap);
        m_transSystemPromptEdit->setFixedHeight(102);
        sysLay->addLayout(sysTop);
        sysLay->addWidget(m_transSystemPromptEdit);

        auto* usrWrap = new QWidget(aiCard);
        auto* usrLay = new QVBoxLayout(usrWrap);
        usrLay->setContentsMargins(0, 0, 0, 0);
        usrLay->setSpacing(4);
        auto* usrTop = new QHBoxLayout();
        usrTop->setContentsMargins(0, 0, 0, 0);
        usrTop->setSpacing(6);
        auto* usrHint = new QLabel(QStringLiteral("变量：{{to}} 与 {{text}}"), usrWrap);
        usrHint->setStyleSheet(QStringLiteral("color: #9CA2B2; font-size: 12px;"));
        auto* usrResetBtn = makeMiniBtn(QStringLiteral("恢复默认"), usrWrap);
        connect(usrResetBtn, &QPushButton::clicked, this, [this]() {
            m_transUserPromptEdit->setPlainText(translator_util::defaultUserPromptTemplate());
        });
        usrTop->addWidget(usrHint, 1);
        usrTop->addWidget(usrResetBtn);
        m_transUserPromptEdit = new QPlainTextEdit(usrWrap);
        m_transUserPromptEdit->setFixedHeight(68);
        usrLay->addLayout(usrTop);
        usrLay->addWidget(m_transUserPromptEdit);

        m_transExtraHeadersEdit = new QPlainTextEdit(aiCard);
        m_transExtraHeadersEdit->setFixedHeight(60);
        m_transExtraHeadersEdit->setStyleSheet(QStringLiteral("font-family: Menlo, Consolas, \"Courier New\", monospace; font-size: 13px;"));

        aiLay->addWidget(makeSettingRow(QStringLiteral("AI 专家角色"), m_transPromptCombo, aiCard));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("Temperature 温度"), m_transTempSpin, aiCard));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("Top-P 核采样"), m_transTopPSpin, aiCard));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("最大输出 Tokens"), m_transMaxTokensSpin, aiCard));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("思考深度 Thinking"), m_transThinkingCombo, aiCard));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("单次请求超时"), m_transTimeoutSpin, aiCard));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("每秒最大请求数"), m_transMaxRpsSpin, aiCard));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("请求体 Extra Body"), extraBodyWrap, aiCard, 140));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("系统提示词"), sysWrap, aiCard, 152));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("用户提示词"), usrWrap, aiCard, 116));
        aiLay->addWidget(makeHairline(aiCard));
        aiLay->addWidget(makeSettingRow(QStringLiteral("自定义请求头"), m_transExtraHeadersEdit, aiCard, 82));
        lay->addWidget(aiCard);
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 5: 翻译引擎 / 自定义接口 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("自定义接口"), page));

        m_customInactiveNote = makeHintLabel(
            QStringLiteral("提示：仅在“基础与接口”中选择“自定义 JSON 接口”引擎时使用以下请求与解析模板。"),
            page);
        lay->addWidget(m_customInactiveNote);

        QFrame* customCard = makeMacCard(page);
        m_customGroup = customCard;
        auto* custLay = new QVBoxLayout(customCard);
        custLay->setContentsMargins(0, 4, 0, 4);
        custLay->setSpacing(0);
        m_transAuthHeaderEdit = new QLineEdit(customCard);
        m_transAuthHeaderEdit->setFixedHeight(kControlHeight);
        m_transAuthHeaderEdit->setPlaceholderText(QStringLiteral("Authorization: Bearer {{key}}"));
        m_transCustomBodyEdit = new QPlainTextEdit(customCard);
        m_transCustomBodyEdit->setFixedHeight(88);
        m_transCustomBodyEdit->setPlaceholderText(QStringLiteral("支持 {{text_json}} {{text}} {{target}} {{target_name}} {{key}} {{model}}"));
        m_transResultPathEdit = new QLineEdit(customCard);
        m_transResultPathEdit->setFixedHeight(kControlHeight);
        m_transResultPathEdit->setPlaceholderText(QStringLiteral("如 translatedText 或 data.items[0].text"));
        custLay->addWidget(makeSettingRow(QStringLiteral("请求头模板"), m_transAuthHeaderEdit, customCard));
        custLay->addWidget(makeHairline(customCard));
        custLay->addWidget(makeSettingRow(QStringLiteral("JSON Body"), m_transCustomBodyEdit, customCard, 104));
        custLay->addWidget(makeHairline(customCard));
        custLay->addWidget(makeSettingRow(QStringLiteral("译文 JSON 路径"), m_transResultPathEdit, customCard));
        lay->addWidget(customCard);
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 6: 录屏与保存 / 保存路径与图片 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("保存路径与图片"), page));

        QFrame* saveCard = makeMacCard(page);
        auto* saveLay = new QVBoxLayout(saveCard);
        saveLay->setContentsMargins(0, 4, 0, 4);
        saveLay->setSpacing(0);

        auto* dirWrap = new QWidget(saveCard);
        auto* dirLay = new QHBoxLayout(dirWrap);
        dirLay->setContentsMargins(0, 0, 0, 0);
        dirLay->setSpacing(6);
        m_saveDirEdit = new QLineEdit(dirWrap);
        m_saveDirEdit->setFixedHeight(kControlHeight);
        auto* browseBtn = new QPushButton(QStringLiteral("浏览..."), dirWrap);
        browseBtn->setFixedHeight(kControlHeight);
        connect(browseBtn, &QPushButton::clicked, this, [this]() {
            QFileDialog* dlg = SettingsDialog::createSaveDirDialog(this, m_saveDirEdit->text());
            if (dlg->exec() == QDialog::Accepted && !dlg->selectedFiles().isEmpty()) {
                m_saveDirEdit->setText(dlg->selectedFiles().constFirst());
                m_saveDirEdit->setCursorPosition(0);
            }
            dlg->deleteLater();
        });
        auto* openBtn = new QPushButton(QStringLiteral("打开"), dirWrap);
        openBtn->setFixedHeight(kControlHeight);
        connect(openBtn, &QPushButton::clicked, this, [this]() {
            const QString d = m_saveDirEdit->text().trimmed();
            if (!d.isEmpty()) {
                QDir().mkpath(d);
                QDesktopServices::openUrl(QUrl::fromLocalFile(d));
            }
        });
        dirLay->addWidget(m_saveDirEdit, 1);
        dirLay->addWidget(browseBtn);
        dirLay->addWidget(openBtn);

        m_saveFormatCombo = new QComboBox(saveCard);
        configureCombo(m_saveFormatCombo);
        m_saveFormatCombo->addItem(QStringLiteral("PNG (无损 · 支持透明圆角)"), QStringLiteral("png"));
        m_saveFormatCombo->addItem(QStringLiteral("JPEG (高压缩)"), QStringLiteral("jpg"));
        m_saveFormatCombo->addItem(QStringLiteral("BMP (位图)"), QStringLiteral("bmp"));

        m_jpegQualitySpin = new QSpinBox(saveCard);
        m_jpegQualitySpin->setRange(50, 100);
        m_jpegQualitySpin->setSuffix(QStringLiteral("%"));
        m_jpegQualitySpin->setFixedHeight(kControlHeight);

        saveLay->addWidget(makeSettingRow(QStringLiteral("默认保存目录"), dirWrap, saveCard));
        saveLay->addWidget(makeHairline(saveCard));
        saveLay->addWidget(makeSettingRow(QStringLiteral("默认图片格式"), m_saveFormatCombo, saveCard));
        saveLay->addWidget(makeHairline(saveCard));
        saveLay->addWidget(makeSettingRow(QStringLiteral("JPEG 画质"), m_jpegQualitySpin, saveCard));
        lay->addWidget(saveCard);
        lay->addWidget(makeHintLabel(QStringLiteral("截图图片（PNG / JPG / BMP）与录屏视频（MOV / MP4 / GIF）默认均保存至此目录，浏览时可查看已有视频与图片。"), page));
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 7: 录屏与保存 / 滚动长截图 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("滚动长截图"), page));

        QFrame* scrollCard = makeMacCard(page);
        auto* scrollLay = new QVBoxLayout(scrollCard);
        scrollLay->setContentsMargins(0, 4, 0, 4);
        scrollLay->setSpacing(0);

        m_scrollModeCombo = new QComboBox(scrollCard);
        configureCombo(m_scrollModeCombo);
        m_scrollModeCombo->addItem(QStringLiteral("自动向下滚动（推荐）"), QStringLiteral("auto"));
        m_scrollModeCombo->addItem(QStringLiteral("手动滚轮控制"), QStringLiteral("manual"));

        m_scrollSpeedCombo = new QComboBox(scrollCard);
        configureCombo(m_scrollSpeedCombo);
        m_scrollSpeedCombo->addItem(QStringLiteral("慢速（高精度 · 适合复杂页面）"), QStringLiteral("slow"));
        m_scrollSpeedCombo->addItem(QStringLiteral("中速（均衡 · 推荐）"), QStringLiteral("medium"));
        m_scrollSpeedCombo->addItem(QStringLiteral("快速（高效长网页）"), QStringLiteral("fast"));

        m_scrollMaxHeightCombo = new QComboBox(scrollCard);
        configureCombo(m_scrollMaxHeightCombo);
        m_scrollMaxHeightCombo->addItem(QStringLiteral("12000 px"), 12000);
        m_scrollMaxHeightCombo->addItem(QStringLiteral("24000 px（默认）"), 24000);
        m_scrollMaxHeightCombo->addItem(QStringLiteral("40000 px"), 40000);
        m_scrollMaxHeightCombo->addItem(QStringLiteral("60000 px"), 60000);

        m_scrollCropSidebarsSwitch = new MacSwitch(scrollCard);
        m_scrollAutoToTopSwitch = new MacSwitch(scrollCard);
        m_scrollAutoStopSwitch = new MacSwitch(scrollCard);

        scrollLay->addWidget(makeSettingRow(QStringLiteral("默认滚动方式"), m_scrollModeCombo, scrollCard));
        scrollLay->addWidget(makeHairline(scrollCard));
        scrollLay->addWidget(makeSettingRow(QStringLiteral("自动滚动速度"), m_scrollSpeedCombo, scrollCard));
        scrollLay->addWidget(makeHairline(scrollCard));
        scrollLay->addWidget(makeSettingRow(QStringLiteral("最大拼接高度"), m_scrollMaxHeightCombo, scrollCard));
        scrollLay->addWidget(makeHairline(scrollCard));
        scrollLay->addWidget(makeSettingRow(QStringLiteral("自动裁剪静态侧边栏"), makeSwitchWrap(m_scrollCropSidebarsSwitch, scrollCard), scrollCard));
        scrollLay->addWidget(makeHairline(scrollCard));
        scrollLay->addWidget(makeSettingRow(QStringLiteral("自动滚动前先回到顶部"), makeSwitchWrap(m_scrollAutoToTopSwitch, scrollCard), scrollCard));
        scrollLay->addWidget(makeHairline(scrollCard));
        scrollLay->addWidget(makeSettingRow(QStringLiteral("触底自动停止滚动"), makeSwitchWrap(m_scrollAutoStopSwitch, scrollCard), scrollCard));
        lay->addWidget(scrollCard);
        lay->addWidget(makeHintLabel(
            QStringLiteral("捕获过程中可随时切换自动/手动滚动；为避免聊天软件或无限流页面误触发下拉刷新或加载历史记录，"
                           "“先回到顶部”默认关闭，直接从当前位置稳定向下拼接。开启“自动裁剪静态侧边栏”可只保留中间滚动正文区。"),
            page));
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 8: 录屏与保存 / 高帧率录屏 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("高帧率录屏"), page));

        QFrame* recCard = makeMacCard(page);
        auto* recLay = new QVBoxLayout(recCard);
        recLay->setContentsMargins(0, 4, 0, 4);
        recLay->setSpacing(0);

        m_recordModeCombo = new QComboBox(recCard);
        configureCombo(m_recordModeCombo);
        m_recordModeCombo->addItem(QStringLiteral("框选区域录屏"), QStringLiteral("region"));
        m_recordModeCombo->addItem(QStringLiteral("App 窗口录屏（锁定并跟随窗口）"), QStringLiteral("window"));
        m_recordModeCombo->addItem(QStringLiteral("全局全屏录屏"), QStringLiteral("fullscreen"));

        m_recordFormatCombo = new QComboBox(recCard);
        configureCombo(m_recordFormatCombo);
        m_recordFormatCombo->addItem(QStringLiteral("MOV (QuickTime H.264 · 双端推荐)"), QStringLiteral("mov"));
        m_recordFormatCombo->addItem(QStringLiteral("MP4 (原生 H.264)"), QStringLiteral("mp4"));
        m_recordFormatCombo->addItem(QStringLiteral("GIF 动图"), QStringLiteral("gif"));

        m_recordFpsCombo = new QComboBox(recCard);
        configureCombo(m_recordFpsCombo);
        for (int f : {15, 24, 30, 60, 120}) {
            const QString suffix = (f == 120)
                ? QStringLiteral(" FPS（极速高刷）")
                : ((f == 60) ? QStringLiteral(" FPS（高帧率流畅）") : QStringLiteral(" FPS"));
            m_recordFpsCombo->addItem(QString::number(f) + suffix, f);
        }

        m_recordCursorSwitch = new MacSwitch(recCard);

        recLay->addWidget(makeSettingRow(QStringLiteral("默认录制模式"), m_recordModeCombo, recCard));
        recLay->addWidget(makeHairline(recCard));
        recLay->addWidget(makeSettingRow(QStringLiteral("默认视频格式"), m_recordFormatCombo, recCard));
        recLay->addWidget(makeHairline(recCard));
        recLay->addWidget(makeSettingRow(QStringLiteral("默认帧率"), m_recordFpsCombo, recCard));
        recLay->addWidget(makeHairline(recCard));
        recLay->addWidget(makeSettingRow(QStringLiteral("录屏包含光标"), makeSwitchWrap(m_recordCursorSwitch, recCard), recCard));
        lay->addWidget(recCard);
        lay->addWidget(makeHintLabel(
            QStringLiteral("macOS 端采用 ScreenCaptureKit SCStream 原生硬件流水线，App 窗口模式支持被遮挡时仍独立录制目标窗口；"
                           "Windows 端采用独立高精度定时采集线程与高码率 H.264 编码，并原生封装标准 QuickTime MOV 容器。"),
            page));
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 9: 软件更新 / 版本与检查 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("版本与检查"), page));

        QFrame* verCard = makeMacCard(page);
        auto* verLay = new QVBoxLayout(verCard);
        verLay->setContentsMargins(0, 4, 0, 4);
        verLay->setSpacing(0);

        auto* verActionWrap = new QWidget(verCard);
        auto* verActionLay = new QHBoxLayout(verActionWrap);
        verActionLay->setContentsMargins(0, 0, 0, 0);
        verActionLay->setSpacing(8);
        auto* verTextLbl = new QLabel(
            QStringLiteral("WhitePin v%1").arg(updater_util::currentVersion()),
            verActionWrap);
        verTextLbl->setStyleSheet(QStringLiteral("color: #F5F8FF; font-weight: 600;"));
        auto* whatsNewBtn = new QPushButton(QStringLiteral("本次更新内容"), verActionWrap);
        whatsNewBtn->setFixedHeight(kControlHeight);
        connect(whatsNewBtn, &QPushButton::clicked, this, &SettingsDialog::showWhatsNewRequested);
        auto* checkUpdBtn = new QPushButton(QStringLiteral("检查更新..."), verActionWrap);
        checkUpdBtn->setObjectName(QStringLiteral("PrimaryBtn"));
        checkUpdBtn->setFixedHeight(kControlHeight);
        connect(checkUpdBtn, &QPushButton::clicked, this, &SettingsDialog::checkUpdatesRequested);
        verActionLay->addWidget(verTextLbl, 1);
        verActionLay->addWidget(whatsNewBtn);
        verActionLay->addWidget(checkUpdBtn);

        verLay->addWidget(makeSettingRow(QStringLiteral("当前版本"), verActionWrap, verCard));
        lay->addWidget(verCard);
#ifdef Q_OS_MACOS
        lay->addWidget(makeHintLabel(
            QStringLiteral("安装包将下载到应用专属缓存目录，校验通过后自动打开系统「安装器」，升级后支持一键删除安装包释放空间。"),
            page));
#else
        lay->addWidget(makeHintLabel(QStringLiteral("更新包下载校验通过后，将等待旧进程完全退出并完成全部文件替换或安装，再自动重新打开 WhitePin。"), page));
#endif
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    // --- Stack 10: 软件更新 / 下载线路与策略 ---
    {
        QVBoxLayout* lay = nullptr;
        QWidget* page = makeSectionPage(&lay);
        lay->addWidget(makePageTitle(QStringLiteral("下载线路与策略"), page));

        QFrame* updCard = makeMacCard(page);
        auto* updLay = new QVBoxLayout(updCard);
        updLay->setContentsMargins(0, 4, 0, 4);
        updLay->setSpacing(0);

        m_updateMirrorCombo = new QComboBox(updCard);
        configureCombo(m_updateMirrorCombo);
        m_updateMirrorCombo->addItem(QStringLiteral("自动优选（并发测速并自动回退 · 推荐）"), QStringLiteral("auto"));
        m_updateMirrorCombo->addItem(QStringLiteral("优先国内镜像加速（ghfast / gh-proxy / wget.la）"), QStringLiteral("mirror"));
        m_updateMirrorCombo->addItem(QStringLiteral("仅直连 GitHub 官方源"), QStringLiteral("direct"));

        m_autoCheckUpdatesSwitch = new MacSwitch(updCard);
        connect(m_autoCheckUpdatesSwitch, &QAbstractButton::toggled, this, &SettingsDialog::autoCheckToggled);

        m_suppressUpdatePromptsSwitch = new MacSwitch(updCard);
        connect(m_suppressUpdatePromptsSwitch, &QAbstractButton::toggled, this, &SettingsDialog::suppressPromptsToggled);

        auto* ignoredCtrlWrap = new QWidget(updCard);
        auto* ignoredCtrlLay = new QHBoxLayout(ignoredCtrlWrap);
        ignoredCtrlLay->setContentsMargins(0, 0, 0, 0);
        ignoredCtrlLay->setSpacing(8);
        m_ignoredVersionLabel = new QLabel(ignoredCtrlWrap);
        m_ignoredVersionLabel->setStyleSheet(QStringLiteral("color: #9AA6BE; font-size: 12px;"));
        auto* restoreIgnoredBtn = new QPushButton(QStringLiteral("恢复此版本提醒"), ignoredCtrlWrap);
        restoreIgnoredBtn->setFixedHeight(kControlHeight);
        connect(restoreIgnoredBtn, &QPushButton::clicked, this, [this]() {
            m_ignoredUpdateVersion.clear();
            m_ignoredVersionRow->setVisible(false);
            emit ignoredVersionCleared();
        });
        ignoredCtrlLay->addWidget(m_ignoredVersionLabel, 1);
        ignoredCtrlLay->addWidget(restoreIgnoredBtn);
        m_ignoredVersionRow = makeConditionalRow(QStringLiteral("已忽略版本"), ignoredCtrlWrap, updCard);
        m_ignoredVersionRow->setVisible(false);

        updLay->addWidget(makeSettingRow(QStringLiteral("下载加速线路"), m_updateMirrorCombo, updCard));
        updLay->addWidget(makeHairline(updCard));
        updLay->addWidget(makeSettingRow(QStringLiteral("自动检查更新"), makeSwitchWrap(m_autoCheckUpdatesSwitch, updCard), updCard));
        updLay->addWidget(makeHairline(updCard));
        updLay->addWidget(makeSettingRow(QStringLiteral("不提示更新"), makeSwitchWrap(m_suppressUpdatePromptsSwitch, updCard), updCard));
        updLay->addWidget(m_ignoredVersionRow);
        lay->addWidget(updCard);
        lay->addWidget(makeHintLabel(
            QStringLiteral("首次启动会在 1 秒内静默检查最新版本；“自动优选”会并发探测 GitHub 直连与多个加速镜像延迟，"
                           "并在下载后校验文件头特征防止坏包覆盖。"),
            page));
        lay->addStretch(1);
        m_stack->addWidget(wrapScrollPage(page));
    }

    if (m_translateService) {
        connect(m_translateService, &TranslateService::translateFinished, this,
                [this](quint64 reqId, const TranslateResult& res) {
                    if (reqId != m_testReqId) return;
                    if (!res.error.isEmpty()) {
                        m_transTestStatus->setStyleSheet(QStringLiteral("color: #FF453A; font-size: 11.5px;"));
                        m_transTestStatus->setText(QStringLiteral("连接失败：%1").arg(res.error));
                    } else {
                        m_transTestStatus->setStyleSheet(QStringLiteral("color: #30D158; font-size: 11.5px;"));
                        m_transTestStatus->setText(QStringLiteral("测试成功：%1").arg(res.translatedText.left(80)));
                    }
                });
    }

    // Two-level navigation tree
    m_categoryTree = {
        {
            {QStringLiteral("全局快捷键"), 0, static_cast<int>(IconId::Settings)},
            {QStringLiteral("截图与贴图"), 1, static_cast<int>(IconId::Select)},
            {QStringLiteral("启动与权限"), 2, static_cast<int>(IconId::Shield)},
        },
        {
            {QStringLiteral("基础与接口"), 3, static_cast<int>(IconId::Translate)},
            {QStringLiteral("AI 模型参数"), 4, static_cast<int>(IconId::OverlayTranslate)},
            {QStringLiteral("自定义接口"), 5, static_cast<int>(IconId::Settings)},
        },
        {
            {QStringLiteral("保存路径与图片"), 6, static_cast<int>(IconId::Folder)},
            {QStringLiteral("滚动长截图"), 7, static_cast<int>(IconId::ScrollCapture)},
            {QStringLiteral("高帧率录屏"), 8, static_cast<int>(IconId::Record)},
        },
        {
            {QStringLiteral("版本与检查"), 9, static_cast<int>(IconId::Update)},
            {QStringLiteral("下载线路与策略"), 10, static_cast<int>(IconId::Shield)},
        },
    };

    connect(m_topCategoryBar, &LiquidSegmentedBar::currentChanged, this, [this](int majorIdx) {
        rebuildSubSidebarForMajor(majorIdx, 0);
    });
    connect(m_subSidebar, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_currentMajor < 0 || m_currentMajor >= m_categoryTree.size()) return;
        const auto& subs = m_categoryTree[m_currentMajor];
        if (row >= 0 && row < subs.size()) {
            m_stack->setCurrentIndex(subs[row].stackIndex);
            adaptHeightToCurrentPage(true);
        }
    });

    rightLay->addWidget(m_stack, 1);
    rightLay->addWidget(makeHairline(rightPane));

    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);
    auto* resetBtn = new QPushButton(QStringLiteral("恢复默认"), rightPane);
    resetBtn->setFixedHeight(kControlHeight);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        setSettings(defaultAppSettings());
    });
    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), rightPane);
    cancelBtn->setFixedHeight(kControlHeight);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    auto* okBtn = new QPushButton(QStringLiteral("保存设置"), rightPane);
    okBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    okBtn->setFixedHeight(kControlHeight);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        emit settingsApplied(currentSettings());
        accept();
    });

    footer->addWidget(resetBtn);
    footer->addStretch(1);
    footer->addWidget(cancelBtn);
    footer->addWidget(okBtn);
    rightLay->addLayout(footer);

    split->addWidget(sidebarHost);
    split->addWidget(rightPane, 1);
    outer->addLayout(split, 1);

    rebuildSubSidebarForMajor(0, 0);
    setSettings(current);
}

int SettingsDialog::majorCategoryCount() const {
    return m_topCategoryBar ? m_topCategoryBar->count() : 0;
}

int SettingsDialog::currentMajorCategory() const {
    return m_currentMajor;
}

void SettingsDialog::selectMajorCategory(int index) {
    if (!m_topCategoryBar || index < 0 || index >= m_categoryTree.size()) return;
    if (m_topCategoryBar->currentIndex() != index) {
        m_topCategoryBar->setCurrentIndex(index, false);
    } else {
        rebuildSubSidebarForMajor(index, 0);
    }
}

int SettingsDialog::subCategoryCount() const {
    return m_subSidebar ? m_subSidebar->count() : 0;
}

void SettingsDialog::selectSubCategory(int index) {
    if (!m_subSidebar || index < 0 || index >= m_subSidebar->count()) return;
    m_subSidebar->setCurrentRow(index);
}

void SettingsDialog::rebuildSubSidebarForMajor(int majorIdx, int preferredSub) {
    if (majorIdx < 0 || majorIdx >= m_categoryTree.size()) return;
    m_currentMajor = majorIdx;
    if (m_subGroupTitle) {
        m_subGroupTitle->setText(majorCategoryTitle(majorIdx));
    }
    const QSignalBlocker b(m_subSidebar);
    m_subSidebar->clear();
    const auto& subs = m_categoryTree[majorIdx];
    for (const SubItemDef& def : subs) {
        auto* item = new QListWidgetItem(makeIcon(static_cast<IconId>(def.iconId), QColor(232, 234, 242), 16), def.label);
        item->setSizeHint(QSize(156, 38));
        m_subSidebar->addItem(item);
    }
    const int target = std::clamp(preferredSub, 0, std::max(0, static_cast<int>(subs.size()) - 1));
    m_subSidebar->setCurrentRow(target);
    if (!subs.isEmpty()) {
        m_stack->setCurrentIndex(subs[target].stackIndex);
    }
    adaptHeightToCurrentPage(isVisible());
}

void SettingsDialog::adaptHeightToCurrentPage(bool preserveTopEdge) {
    if (!m_stack) return;
    QWidget* pageHost = m_stack->currentWidget();
    if (!pageHost) return;

    QWidget* inner = pageHost;
    if (auto* sa = qobject_cast<QScrollArea*>(pageHost)) {
        if (sa->widget()) inner = sa->widget();
    }

    const int contentW = std::max(460, width() - 178 - 44);
    if (QLayout* lay = inner->layout()) {
        lay->activate();
    }
    int innerH = inner->hasHeightForWidth() ? inner->heightForWidth(contentW) : inner->sizeHint().height();
    if (innerH <= 0) innerH = inner->sizeHint().height();

    // Top bar (58) + rightPane margins/spacing (26+20) + hairline + footer (42) + breathing room (18)
    const int chromeH = (m_topBar ? m_topBar->height() : 58) + 98;
    const QScreen* scr = screen() ? screen() : QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1440, 900);

    const QRect curGeom = geometry();
    const int topY = preserveTopEdge ? curGeom.top() : avail.top() + 48;
    const int maxBelowTop = std::max(380, avail.bottom() - topY - 24);
    const int hardCap = std::min(720, std::max(420, avail.height() - 64));
    const int targetH = std::clamp(innerH + chromeH, 380, std::min(maxBelowTop, hardCap));

    if (preserveTopEdge && isVisible()) {
        setGeometry(curGeom.left(), curGeom.top(), curGeom.width(), targetH);
    } else {
        resize(width(), targetH);
    }
}

void SettingsDialog::updatePrivilegeBadge() {
    if (!m_privilegeStatusLabel) return;
    const bool elevated = isProcessElevated();
    m_privilegeStatusLabel->setText(
        elevated ? QStringLiteral("当前：管理员高权限（可截取高权限窗口）")
                 : QStringLiteral("当前：普通用户权限"));
    m_privilegeStatusLabel->setStyleSheet(
        elevated ? QStringLiteral("color: #30D158; font-size: 12px; font-weight: 600;")
                 : QStringLiteral("color: #FFB340; font-size: 12px; font-weight: 600;"));
    if (m_elevateRestartBtn) {
        m_elevateRestartBtn->setVisible(!elevated);
    }
}

QFileDialog* SettingsDialog::createSaveDirDialog(QWidget* parent, const QString& initialDir) {
    QString startDir = initialDir.trimmed();
    while (!startDir.isEmpty() && (!QFileInfo::exists(startDir) || !QFileInfo(startDir).isDir())) {
        const QString next = QFileInfo(startDir).path();
        if (next == startDir) {
            startDir.clear();
            break;
        }
        startDir = next;
    }
    if (startDir.isEmpty()) {
        startDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (startDir.isEmpty()) startDir = QDir::homePath();
    }

    auto* dlg = new QFileDialog(parent, QStringLiteral("选择默认保存目录（支持查看视频与图片）"), startDir);
    dlg->setOption(QFileDialog::DontUseNativeDialog, true);
    dlg->setFileMode(QFileDialog::Directory);
    dlg->setOption(QFileDialog::ShowDirsOnly, false);
    dlg->setNameFilters({
        QStringLiteral("图片与视频格式 (*.mov *.mp4 *.gif *.mkv *.avi *.webm *.png *.jpg *.jpeg *.bmp)"),
        QStringLiteral("视频格式 (*.mov *.mp4 *.gif *.mkv *.avi *.webm)"),
        QStringLiteral("图片格式 (*.png *.jpg *.jpeg *.bmp)"),
        QStringLiteral("所有文件 (*)")
    });
    dlg->setLabelText(QFileDialog::Accept, QStringLiteral("选择此目录"));
    dlg->setLabelText(QFileDialog::FileType, QStringLiteral("显示文件格式："));

    QList<QUrl> sidebarUrls;
    auto pushLoc = [&](QStandardPaths::StandardLocation loc) {
        const QString p = QStandardPaths::writableLocation(loc);
        if (!p.isEmpty() && QFileInfo::exists(p)) {
            const QUrl u = QUrl::fromLocalFile(p);
            if (!sidebarUrls.contains(u)) sidebarUrls.push_back(u);
        }
    };
    pushLoc(QStandardPaths::DesktopLocation);
    pushLoc(QStandardPaths::DocumentsLocation);
    pushLoc(QStandardPaths::PicturesLocation);
    pushLoc(QStandardPaths::MoviesLocation);
    pushLoc(QStandardPaths::DownloadLocation);
    pushLoc(QStandardPaths::HomeLocation);
    if (!sidebarUrls.isEmpty()) {
        dlg->setSidebarUrls(sidebarUrls);
    }

    dlg->setStyleSheet(theme::darkDialogQss());
    dlg->resize(760, 480);
    for (QComboBox* cb : dlg->findChildren<QComboBox*>()) {
        theme::polishDarkCombo(cb);
    }
    return dlg;
}

void SettingsDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!m_styled) {
        m_styled = true;
        applyLiquidGlassBackdrop(this, true);
        adaptHeightToCurrentPage(false);
    }
    activateAppForDialog(this);
    refreshPlatformPermissionSummary();
    updatePrivilegeBadge();
}

void SettingsDialog::refreshPlatformPermissionSummary() {
    if (!m_macPermSummaryLabel) return;
    const PlatformPermissionStatus st = queryPlatformPermissions();
    const QString sr = st.screenRecording ? QStringLiteral("屏幕录制: 已授权") : QStringLiteral("屏幕录制: 未授权");
    const QString ax = st.accessibility ? QStringLiteral("辅助功能: 已授权") : QStringLiteral("辅助功能: 未授权");
    m_macPermSummaryLabel->setText(sr + QStringLiteral("  |  ") + ax);
    m_macPermSummaryLabel->setStyleSheet(
        st.screenRecording
            ? QStringLiteral("color: #30D158; font-size: 12px;")
            : QStringLiteral("color: #FFB340; font-size: 12px; font-weight: 600;"));
}

void SettingsDialog::syncUpdatePreferences(
    bool autoCheckUpdates,
    bool suppressUpdatePrompts,
    const QString& ignoredVersion) {
    {
        const QSignalBlocker b1(m_autoCheckUpdatesSwitch);
        const QSignalBlocker b2(m_suppressUpdatePromptsSwitch);
        m_autoCheckUpdatesSwitch->setChecked(autoCheckUpdates);
        m_suppressUpdatePromptsSwitch->setChecked(suppressUpdatePrompts);
    }
    m_ignoredUpdateVersion = ignoredVersion.trimmed();
    m_ignoredVersionRow->setVisible(!m_ignoredUpdateVersion.isEmpty());
    if (!m_ignoredUpdateVersion.isEmpty()) {
        m_ignoredVersionLabel->setText(QStringLiteral("v%1").arg(m_ignoredUpdateVersion));
    }
}

void SettingsDialog::onProviderChanged(int) {
    const QString p = m_transProviderCombo->currentData().toString();
    const TranslateProviderPreset* preset = translator_util::findProviderPreset(p);
    if (!m_suppressProviderPreset && preset) {
        if ((!preset->needsUrl || isKnownPresetUrl(m_transUrlEdit->text())) && !preset->defaultUrl.isEmpty()) {
            m_transUrlEdit->setText(preset->defaultUrl);
            m_transUrlEdit->setCursorPosition(0);
        }
        const QSignalBlocker b(m_transModelCombo);
        m_transModelCombo->clear();
        for (const QString& m : preset->models) {
            m_transModelCombo->addItem(m);
        }
        if (!preset->models.isEmpty()) {
            m_transModelCombo->setCurrentIndex(0);
        }
    }
    updateProviderFieldVisibility();
}

void SettingsDialog::updateProviderFieldVisibility() {
    const QString p = m_transProviderCombo->currentData().toString();
    const TranslateProviderPreset* preset = translator_util::findProviderPreset(p);
    const bool isFreeNoKey = (p == QLatin1String("google_free") || p == QLatin1String("youdao_free"));
    const bool showUrl = preset ? preset->needsUrl : true;
    const bool showModel = preset ? preset->supportsModel : false;
    const bool showAppId = preset ? preset->needsAppId : false;
    const bool showPrompt = preset ? preset->supportsPrompt : false;
    const bool showCustom = preset ? preset->isCustom : false;

    m_transUrlRow->setVisible(showUrl);
    m_transKeyRow->setVisible(!isFreeNoKey);
    m_transModelRow->setVisible(showModel);
    m_transAppIdRow->setVisible(showAppId);
    if (showAppId) {
        if (auto* appIdLbl = m_transAppIdRow->findChild<QLabel*>()) {
            appIdLbl->setText(p == QLatin1String("azure_translator")
                                  ? QStringLiteral("Azure 区域 (可选)")
                                  : QStringLiteral("百度 AppID"));
        }
        m_transAppIdEdit->setPlaceholderText(p == QLatin1String("azure_translator")
                                                 ? QStringLiteral("如 eastasia / global（全局资源可留空）")
                                                 : QStringLiteral("百度翻译开放平台 APP ID"));
    }

    if (m_aiInactiveNote) m_aiInactiveNote->setVisible(!showPrompt);
    if (m_aiGroup) m_aiGroup->setEnabled(showPrompt);
    if (m_customInactiveNote) m_customInactiveNote->setVisible(!showCustom);
    if (m_customGroup) m_customGroup->setEnabled(showCustom);

    m_transHintLabel->setText(preset ? preset->hint : QString());
    if (isVisible()) {
        adaptHeightToCurrentPage(true);
    }
}

void SettingsDialog::testTranslationConnection() {
    if (!m_translateService) {
        m_transTestStatus->setStyleSheet(QStringLiteral("color: #FF453A; font-size: 11.5px;"));
        m_transTestStatus->setText(QStringLiteral("内部翻译服务未就绪"));
        return;
    }
    m_transTestStatus->setStyleSheet(QStringLiteral("color: #0A84FF; font-size: 11.5px;"));
    m_transTestStatus->setText(QStringLiteral("正在测试连接..."));
    const TranslateConfig cfg = TranslateConfig::fromSettings(currentSettings());
    m_testReqId = m_translateService->translateAsync(cfg, QStringLiteral("Hello WhitePin"));
}

void SettingsDialog::setSettings(const AppSettings& s) {
    m_hkCapture->setKeySequence(QKeySequence::fromString(s.hotkeyCapture, QKeySequence::PortableText));
    m_hkTranslateCapture->setKeySequence(QKeySequence::fromString(s.hotkeyTranslateCapture, QKeySequence::PortableText));
    m_hkPin->setKeySequence(QKeySequence::fromString(s.hotkeyPin, QKeySequence::PortableText));
    m_hkTogglePins->setKeySequence(QKeySequence::fromString(s.hotkeyTogglePins, QKeySequence::PortableText));
    m_hkDisableCt->setKeySequence(QKeySequence::fromString(s.hotkeyDisableClickThrough, QKeySequence::PortableText));

    const int clampedCorner = std::clamp(s.captureCornerRadius, 0, 48);
    {
        const QSignalBlocker bs(m_cornerRadiusSlider);
        const QSignalBlocker bn(m_cornerRadiusSpin);
        m_cornerRadiusSlider->setValue(clampedCorner);
        m_cornerRadiusSpin->setValue(clampedCorner);
    }

    const int dcIdx = m_doubleClickCombo->findData(s.pinDoubleClickAction);
    m_doubleClickCombo->setCurrentIndex(dcIdx >= 0 ? dcIdx : 0);

    const int langIdx = m_ocrLangCombo->findData(s.ocrLanguage);
    m_ocrLangCombo->setCurrentIndex(langIdx >= 0 ? langIdx : 0);

    {
        const QSignalBlocker ba(m_autostartSwitch);
        const QSignalBlocker bae(m_autostartElevatedSwitch);
        m_autostartSwitch->setChecked(s.autostart);
        m_autostartElevatedSwitch->setChecked(s.autostartElevated);
    }
    if (m_autostartElevatedRow) m_autostartElevatedRow->setEnabled(s.autostart);

    m_suppressProviderPreset = true;
    const int dispIdx = m_transDisplayCombo->findData(s.translateDisplayMode);
    m_transDisplayCombo->setCurrentIndex(dispIdx >= 0 ? dispIdx : 0);

    const int provIdx = m_transProviderCombo->findData(s.translateProvider);
    m_transProviderCombo->setCurrentIndex(provIdx >= 0 ? provIdx : 0);
    m_transServiceNameEdit->setText(s.translateServiceName);
    m_transServiceNameEdit->setCursorPosition(0);

    const TranslateProviderPreset* preset = translator_util::findProviderPreset(m_transProviderCombo->currentData().toString());
    {
        const QSignalBlocker bm(m_transModelCombo);
        m_transModelCombo->clear();
        if (preset) {
            for (const QString& m : preset->models) {
                m_transModelCombo->addItem(m);
            }
        }
        m_transModelCombo->setCurrentText(s.translateModel);
    }
    m_transCustomModelEdit->setText(s.translateModel);
    m_transCustomModelBtn->setChecked(s.translateCustomModelEnabled);
    m_transModelCombo->setVisible(!s.translateCustomModelEnabled);
    m_transCustomModelEdit->setVisible(s.translateCustomModelEnabled);

    m_transUrlEdit->setText(s.translateApiUrl);
    m_transUrlEdit->setCursorPosition(0);
    m_transKeyEdit->setText(s.translateApiKey);
    m_transAppIdEdit->setText(s.translateAppId);
    const int tIdx = m_transTargetCombo->findData(s.translateTargetLang);
    m_transTargetCombo->setCurrentIndex(tIdx >= 0 ? tIdx : 0);

    const int prIdx = m_transPromptCombo->findData(s.translatePromptPreset);
    m_transPromptCombo->setCurrentIndex(prIdx >= 0 ? prIdx : 0);
    m_transTempSpin->setValue(std::clamp(s.translateTemperature, 0.0, 2.0));
    m_transTopPSpin->setValue(std::clamp(s.translateTopP, 0.0, 1.0));
    m_transMaxTokensSpin->setValue(std::clamp(s.translateMaxTokens, 0, 65536));
    const int thIdx = m_transThinkingCombo->findData(s.translateThinkingLevel);
    m_transThinkingCombo->setCurrentIndex(thIdx >= 0 ? thIdx : 0);
    m_transTimeoutSpin->setValue(std::clamp(s.translateTimeoutSec, 5, 120));
    m_transMaxRpsSpin->setValue(std::clamp(s.translateMaxRps, 1, 60));

    m_transExtraBodyEdit->setPlainText(s.translateExtraBody);
    const QString initSysPrompt = !s.translateSystemPrompt.trimmed().isEmpty()
        ? s.translateSystemPrompt
        : ((s.translatePromptPreset == QLatin1String("custom") && !s.translateCustomPrompt.trimmed().isEmpty())
               ? s.translateCustomPrompt
               : translator_util::defaultSystemPromptForPreset(s.translatePromptPreset));
    m_transSystemPromptEdit->setPlainText(initSysPrompt);
    m_transUserPromptEdit->setPlainText(s.translateUserPrompt);
    m_transExtraHeadersEdit->setPlainText(s.translateExtraHeaders);

    m_transAuthHeaderEdit->setText(s.translateCustomAuthHeader);
    m_transCustomBodyEdit->setPlainText(s.translateCustomBody);
    m_transResultPathEdit->setText(s.translateCustomResultPath);
    m_suppressProviderPreset = false;
    updateProviderFieldVisibility();

    m_saveDirEdit->setText(s.saveDir);
    m_saveDirEdit->setCursorPosition(0);
    const int fmtIdx = m_saveFormatCombo->findData(s.saveFormat);
    m_saveFormatCombo->setCurrentIndex(fmtIdx >= 0 ? fmtIdx : 0);
    m_jpegQualitySpin->setValue(s.jpegQuality);

    const int sModeIdx = m_scrollModeCombo->findData(s.scrollMode);
    m_scrollModeCombo->setCurrentIndex(sModeIdx >= 0 ? sModeIdx : 0);
    const int sSpdIdx = m_scrollSpeedCombo->findData(s.scrollSpeed);
    m_scrollSpeedCombo->setCurrentIndex(sSpdIdx >= 0 ? sSpdIdx : 1);
    const int clampedMaxH = std::clamp(s.scrollMaxHeight, 4000, 60000);
    int sMaxIdx = m_scrollMaxHeightCombo->findData(clampedMaxH);
    if (sMaxIdx < 0) {
        m_scrollMaxHeightCombo->addItem(QStringLiteral("%1 px（自定义）").arg(clampedMaxH), clampedMaxH);
        sMaxIdx = m_scrollMaxHeightCombo->count() - 1;
    }
    m_scrollMaxHeightCombo->setCurrentIndex(sMaxIdx);
    m_scrollCropSidebarsSwitch->setChecked(s.scrollCropSidebars);
    m_scrollAutoToTopSwitch->setChecked(s.scrollAutoToTop);
    m_scrollAutoStopSwitch->setChecked(s.scrollAutoStop);

    const int rModeIdx = m_recordModeCombo->findData(s.recordMode);
    m_recordModeCombo->setCurrentIndex(rModeIdx >= 0 ? rModeIdx : 0);
    const int rFmtIdx = m_recordFormatCombo->findData(s.recordFormat);
    m_recordFormatCombo->setCurrentIndex(rFmtIdx >= 0 ? rFmtIdx : 1);
    int rFpsIdx = m_recordFpsCombo->findData(s.recordFps);
    if (rFpsIdx < 0) {
        rFpsIdx = (s.recordFps >= 90) ? 4 : ((s.recordFps >= 45) ? 3 : ((s.recordFps >= 27) ? 2 : ((s.recordFps >= 20) ? 1 : 0)));
    }
    m_recordFpsCombo->setCurrentIndex(rFpsIdx);
    m_recordCursorSwitch->setChecked(s.recordCursor);

    const int mirIdx = m_updateMirrorCombo->findData(s.updateMirrorMode);
    m_updateMirrorCombo->setCurrentIndex(mirIdx >= 0 ? mirIdx : 0);

    m_cachedLastSeenVersion = s.lastSeenVersion;
    syncUpdatePreferences(s.autoCheckUpdates, s.suppressUpdatePrompts, s.ignoredUpdateVersion);
}

AppSettings SettingsDialog::currentSettings() const {
    AppSettings s;
    s.hotkeyCapture = m_hkCapture->keySequence().toString(QKeySequence::PortableText);
    s.hotkeyTranslateCapture = m_hkTranslateCapture->keySequence().toString(QKeySequence::PortableText);
    s.hotkeyPin = m_hkPin->keySequence().toString(QKeySequence::PortableText);
    s.hotkeyTogglePins = m_hkTogglePins->keySequence().toString(QKeySequence::PortableText);
    s.hotkeyDisableClickThrough = m_hkDisableCt->keySequence().toString(QKeySequence::PortableText);

    s.captureCornerRadius = m_cornerRadiusSpin->value();
    s.pinDoubleClickAction = m_doubleClickCombo->currentData().toString();
    s.ocrLanguage = m_ocrLangCombo->currentData().toString();
    s.autostart = m_autostartSwitch->isChecked();
    s.autostartElevated = m_autostartElevatedSwitch->isChecked();

    s.translateDisplayMode = m_transDisplayCombo->currentData().toString();
    s.translateProvider = m_transProviderCombo->currentData().toString();
    s.translateServiceName = m_transServiceNameEdit->text().trimmed();
    s.translateApiUrl = m_transUrlEdit->text().trimmed();
    s.translateApiKey = m_transKeyEdit->text();
    s.translateCustomModelEnabled = m_transCustomModelBtn->isChecked();
    s.translateModel = s.translateCustomModelEnabled
        ? m_transCustomModelEdit->text().trimmed()
        : m_transModelCombo->currentText().trimmed();
    s.translateAppId = m_transAppIdEdit->text().trimmed();
    s.translateTargetLang = m_transTargetCombo->currentData().toString();

    s.translatePromptPreset = m_transPromptCombo->currentData().toString();
    s.translateTemperature = m_transTempSpin->value();
    s.translateTopP = m_transTopPSpin->value();
    s.translateMaxTokens = m_transMaxTokensSpin->value();
    s.translateThinkingLevel = m_transThinkingCombo->currentData().toString();
    s.translateTimeoutSec = m_transTimeoutSpin->value();
    s.translateMaxRps = m_transMaxRpsSpin->value();
    s.translateExtraBody = m_transExtraBodyEdit->toPlainText();
    s.translateSystemPrompt = m_transSystemPromptEdit->toPlainText();
    s.translateUserPrompt = m_transUserPromptEdit->toPlainText();
    if (s.translatePromptPreset == QLatin1String("custom")) {
        s.translateCustomPrompt = s.translateSystemPrompt;
    }
    s.translateExtraHeaders = m_transExtraHeadersEdit->toPlainText();

    s.translateCustomAuthHeader = m_transAuthHeaderEdit->text().trimmed();
    s.translateCustomBody = m_transCustomBodyEdit->toPlainText();
    s.translateCustomResultPath = m_transResultPathEdit->text().trimmed();

    s.saveDir = m_saveDirEdit->text().trimmed();
    s.saveFormat = m_saveFormatCombo->currentData().toString();
    s.jpegQuality = m_jpegQualitySpin->value();

    s.scrollMode = m_scrollModeCombo->currentData().toString();
    s.scrollSpeed = m_scrollSpeedCombo->currentData().toString();
    s.scrollMaxHeight = m_scrollMaxHeightCombo->currentData().toInt();
    s.scrollCropSidebars = m_scrollCropSidebarsSwitch->isChecked();
    s.scrollAutoToTop = m_scrollAutoToTopSwitch->isChecked();
    s.scrollAutoStop = m_scrollAutoStopSwitch->isChecked();

    s.recordMode = m_recordModeCombo->currentData().toString();
    s.recordFormat = m_recordFormatCombo->currentData().toString();
    s.recordFps = m_recordFpsCombo->currentData().toInt();
    s.recordCursor = m_recordCursorSwitch->isChecked();

    s.updateMirrorMode = m_updateMirrorCombo->currentData().toString();
    s.autoCheckUpdates = m_autoCheckUpdatesSwitch->isChecked();
    s.suppressUpdatePrompts = m_suppressUpdatePromptsSwitch->isChecked();
    s.ignoredUpdateVersion = m_ignoredUpdateVersion;
    s.lastSeenVersion = m_cachedLastSeenVersion;
    return s;
}
