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
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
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

constexpr int kControlHeight = 30;
constexpr int kRowMinHeight = 44;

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
    lay->setContentsMargins(14, 7, 14, 7);
    lay->setSpacing(12);
    auto* lbl = new QLabel(title, row);
    lbl->setFixedWidth(134);
    lbl->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    lbl->setStyleSheet(QStringLiteral("color: #E7ECF6; font-size: 13px;"));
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

QLabel* makePageTitle(const QString& text, QWidget* parent) {
    auto* lbl = new QLabel(text, parent);
    lbl->setMinimumHeight(24);
    lbl->setStyleSheet(QStringLiteral("color: #F5F7FC; font-size: 15px; font-weight: 600; padding-bottom: 2px;"));
    return lbl;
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

}  // namespace

SettingsDialog::SettingsDialog(
    const AppSettings& current,
    TranslateService* translateService,
    QWidget* parent)
    : QDialog(parent), m_translateService(translateService) {
    setWindowTitle(QStringLiteral("WhitePin 偏好设置"));
    setWindowIcon(QIcon(QStringLiteral(":/app_icon.png")));
    resize(780, 580);
    setMinimumSize(720, 520);
    setStyleSheet(theme::darkDialogQss());

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* split = new QHBoxLayout();
    split->setContentsMargins(0, 0, 0, 0);
    split->setSpacing(0);

    // Left sidebar
    auto* sidebarHost = new QWidget(this);
    sidebarHost->setObjectName(QStringLiteral("SidebarHost"));
    sidebarHost->setFixedWidth(164);
    auto* sideLay = new QVBoxLayout(sidebarHost);
    sideLay->setContentsMargins(0, 14, 0, 12);
    sideLay->setSpacing(6);

    auto* brandBox = new QWidget(sidebarHost);
    auto* brandLay = new QVBoxLayout(brandBox);
    brandLay->setContentsMargins(16, 2, 16, 6);
    brandLay->setSpacing(2);
    auto* brandTitle = new QLabel(QStringLiteral("WhitePin"), brandBox);
    brandTitle->setStyleSheet(QStringLiteral("color: #F5F7FC; font-size: 14px; font-weight: 700;"));
    auto* brandSub = new QLabel(QStringLiteral("偏好设置"), brandBox);
    brandSub->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px;"));
    brandLay->addWidget(brandTitle);
    brandLay->addWidget(brandSub);
    sideLay->addWidget(brandBox);

    m_sidebar = new QListWidget(sidebarHost);
    m_sidebar->setObjectName(QStringLiteral("MacSidebar"));
    m_sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_sidebar->setIconSize(QSize(15, 15));
    m_sidebar->setSpacing(3);
    auto addSideItem = [&](IconId icon, const QString& label) {
        auto* item = new QListWidgetItem(makeIcon(icon, Qt::white, 15), label);
        item->setSizeHint(QSize(144, 34));
        m_sidebar->addItem(item);
    };
    addSideItem(IconId::Settings, QStringLiteral("通用与截图"));
    addSideItem(IconId::Translate, QStringLiteral("翻译引擎"));
    addSideItem(IconId::Record, QStringLiteral("录屏与保存"));
    addSideItem(IconId::Update, QStringLiteral("软件更新"));
    sideLay->addWidget(m_sidebar, 1);

    // Right stacked pages + footer
    auto* rightPane = new QWidget(this);
    auto* rightLay = new QVBoxLayout(rightPane);
    rightLay->setContentsMargins(20, 16, 18, 14);
    rightLay->setSpacing(12);

    m_stack = new QStackedWidget(rightPane);

    auto wrapScrollPage = [&](QWidget* innerPage) {
        auto* area = new QScrollArea(m_stack);
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setWidget(innerPage);
        return area;
    };

    // =========================================================================
    // Page 1: General & Capture
    // =========================================================================
    auto* pageGen = new QWidget();
    auto* genLay = new QVBoxLayout(pageGen);
    genLay->setSizeConstraint(QLayout::SetMinimumSize);
    genLay->setContentsMargins(0, 0, 8, 12);
    genLay->setSpacing(10);

    genLay->addWidget(makePageTitle(QStringLiteral("通用与截图"), pageGen));

    auto* hkTitle = new QLabel(QStringLiteral("全局快捷键"), pageGen);
    hkTitle->setObjectName(QStringLiteral("SectionHeader"));
    genLay->addWidget(hkTitle);

    QFrame* hkCard = makeMacCard(pageGen);
    auto* hkCardLay = new QVBoxLayout(hkCard);
    hkCardLay->setContentsMargins(0, 2, 0, 2);
    hkCardLay->setSpacing(0);

    m_hkCapture = makeHotkeyEdit(hkCard);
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
        clr->setFixedSize(56, kControlHeight);
        connect(clr, &QPushButton::clicked, ed, &QKeySequenceEdit::clear);
        hl->addWidget(clr);
        return w;
    };

    hkCardLay->addWidget(makeSettingRow(QStringLiteral("智能截图"), makeHkWrap(m_hkCapture), hkCard));
    hkCardLay->addWidget(makeHairline(hkCard));
    hkCardLay->addWidget(makeSettingRow(QStringLiteral("剪贴板贴图"), makeHkWrap(m_hkPin), hkCard));
    hkCardLay->addWidget(makeHairline(hkCard));
    hkCardLay->addWidget(makeSettingRow(QStringLiteral("显隐全部贴图"), makeHkWrap(m_hkTogglePins), hkCard));
    hkCardLay->addWidget(makeHairline(hkCard));
    hkCardLay->addWidget(makeSettingRow(QStringLiteral("解除鼠标穿透"), makeHkWrap(m_hkDisableCt), hkCard));
    genLay->addWidget(hkCard);

    auto* appearTitle = new QLabel(QStringLiteral("截图外观"), pageGen);
    appearTitle->setObjectName(QStringLiteral("SectionHeader"));
    genLay->addWidget(appearTitle);

    QFrame* appearCard = makeMacCard(pageGen);
    auto* appearCardLay = new QVBoxLayout(appearCard);
    appearCardLay->setContentsMargins(0, 2, 0, 2);
    appearCardLay->setSpacing(0);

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

    appearCardLay->addWidget(makeSettingRow(QStringLiteral("截图圆角半径"), cornerWrap, appearCard));
    genLay->addWidget(appearCard);

    auto* cornerHint = new QLabel(
        QStringLiteral("0 px 为直角；PNG / 剪贴板 / 桌面贴图保留透明圆角，JPG / BMP 保存时自动填充白底。"),
        pageGen);
    cornerHint->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px; padding: 2px 2px 4px 2px;"));
    cornerHint->setWordWrap(true);
    cornerHint->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    genLay->addWidget(cornerHint);

    auto* pinTitle = new QLabel(QStringLiteral("贴图、离线 OCR 与系统"), pageGen);
    pinTitle->setObjectName(QStringLiteral("SectionHeader"));
    genLay->addWidget(pinTitle);

    QFrame* pinCard = makeMacCard(pageGen);
    auto* pinCardLay = new QVBoxLayout(pinCard);
    pinCardLay->setContentsMargins(0, 2, 0, 2);
    pinCardLay->setSpacing(0);

    m_doubleClickCombo = new QComboBox(pinCard);
    configureCombo(m_doubleClickCombo);
    m_doubleClickCombo->addItem(QStringLiteral("关闭贴图"), QStringLiteral("close"));
    m_doubleClickCombo->addItem(QStringLiteral("切换缩略图模式"), QStringLiteral("thumbnail"));

    m_ocrLangCombo = new QComboBox(pinCard);
    configureCombo(m_ocrLangCombo);
    for (const auto& pair : OcrService::availableLanguages()) {
        m_ocrLangCombo->addItem(pair.second, pair.first);
    }

    auto* autoWrap = new QWidget(pinCard);
    auto* autoLay = new QHBoxLayout(autoWrap);
    autoLay->setContentsMargins(0, 0, 0, 0);
    m_autostartSwitch = new MacSwitch(autoWrap);
    autoLay->addStretch(1);
    autoLay->addWidget(m_autostartSwitch);

    pinCardLay->addWidget(makeSettingRow(QStringLiteral("双击贴图行为"), m_doubleClickCombo, pinCard));
    pinCardLay->addWidget(makeHairline(pinCard));
    pinCardLay->addWidget(makeSettingRow(QStringLiteral("离线 OCR 语言"), m_ocrLangCombo, pinCard));
    pinCardLay->addWidget(makeHairline(pinCard));
    pinCardLay->addWidget(makeSettingRow(QStringLiteral("开机自动启动"), autoWrap, pinCard));
    genLay->addWidget(pinCard);

    if (isMacPermissionFlowSupported()) {
        auto* permTitle = new QLabel(QStringLiteral("macOS 系统权限"), pageGen);
        permTitle->setObjectName(QStringLiteral("SectionHeader"));
        genLay->addWidget(permTitle);

        QFrame* permCard = makeMacCard(pageGen);
        auto* permLay = new QVBoxLayout(permCard);
        permLay->setContentsMargins(0, 2, 0, 2);
        permLay->setSpacing(0);

        auto* permRowWrap = new QWidget(permCard);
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

        permLay->addWidget(makeSettingRow(QStringLiteral("屏幕录制 / 辅助功能"), permRowWrap, permCard));
        genLay->addWidget(permCard);
        refreshPlatformPermissionSummary();
    }
    genLay->addStretch(1);

    m_stack->addWidget(wrapScrollPage(pageGen));

    // =========================================================================
    // Page 2: Translation Engine
    // =========================================================================
    auto* pageTrans = new QWidget();
    auto* transLay = new QVBoxLayout(pageTrans);
    transLay->setSizeConstraint(QLayout::SetMinimumSize);
    transLay->setContentsMargins(0, 0, 8, 12);
    transLay->setSpacing(10);

    transLay->addWidget(makePageTitle(QStringLiteral("翻译引擎"), pageTrans));

    auto* transTitle = new QLabel(QStringLiteral("翻译方式与服务接口"), pageTrans);
    transTitle->setObjectName(QStringLiteral("SectionHeader"));
    transLay->addWidget(transTitle);

    QFrame* apiCard = makeMacCard(pageTrans);
    auto* apiCardLay = new QVBoxLayout(apiCard);
    apiCardLay->setContentsMargins(0, 2, 0, 2);
    apiCardLay->setSpacing(0);

    m_transDisplayCombo = new QComboBox(apiCard);
    configureCombo(m_transDisplayCombo);
    m_transDisplayCombo->addItem(QStringLiteral("选区直接覆盖翻译（欧陆词典风格 · 选区内原位覆盖）"), QStringLiteral("overlay"));
    m_transDisplayCombo->addItem(QStringLiteral("独立对照弹窗"), QStringLiteral("popup"));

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
    m_transKeyShowBtn->setFixedSize(56, kControlHeight);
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
    m_transCustomModelBtn->setFixedSize(64, kControlHeight);
    m_transCustomModelBtn->setToolTip(QStringLiteral("勾选后自由输入任意自定义模型名"));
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
    transLay->addWidget(apiCard);

    m_transHintLabel = new QLabel(pageTrans);
    m_transHintLabel->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px; padding: 2px 2px 4px 2px;"));
    m_transHintLabel->setWordWrap(true);
    m_transHintLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    transLay->addWidget(m_transHintLabel);

    // AI advanced parameters & prompts card (Immersive Translate inspired)
    m_aiTitleLabel = new QLabel(QStringLiteral("AI 模型与高级请求参数（参考沉浸式翻译）"), pageTrans);
    m_aiTitleLabel->setObjectName(QStringLiteral("SectionHeader"));
    transLay->addWidget(m_aiTitleLabel);

    QFrame* aiCard = makeMacCard(pageTrans);
    m_aiGroup = aiCard;
    auto* aiLay = new QVBoxLayout(aiCard);
    aiLay->setContentsMargins(0, 2, 0, 2);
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

    auto makeMiniBtn = [](const QString& txt, QWidget* parent) {
        auto* b = new QPushButton(txt, parent);
        b->setFixedHeight(22);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background: rgba(255,255,255,14); color: #DCE3F2; border: 1px solid rgba(255,255,255,22); "
            "border-radius: 4px; padding: 1px 8px; font-size: 11px; min-height: 0px; }"
            "QPushButton:hover { background: rgba(255,255,255,26); }"));
        return b;
    };

    // Extra Body JSON row with fill-template & clear helpers
    auto* extraBodyWrap = new QWidget(aiCard);
    auto* extraBodyLay = new QVBoxLayout(extraBodyWrap);
    extraBodyLay->setContentsMargins(0, 0, 0, 0);
    extraBodyLay->setSpacing(4);
    auto* ebTop = new QHBoxLayout();
    ebTop->setContentsMargins(0, 0, 0, 0);
    ebTop->setSpacing(6);
    auto* ebHint = new QLabel(QStringLiteral("深度合并进官方请求体（如 thinkingConfig）"), extraBodyWrap);
    ebHint->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px;"));
    auto* ebFillBtn = makeMiniBtn(QStringLiteral("填入示例"), extraBodyWrap);
    auto* ebClearBtn = makeMiniBtn(QStringLiteral("清空"), extraBodyWrap);
    connect(ebFillBtn, &QPushButton::clicked, this, [this]() {
        const QString p = m_transProviderCombo->currentData().toString();
        const QString m = m_transCustomModelBtn->isChecked()
            ? m_transCustomModelEdit->text().trimmed()
            : m_transModelCombo->currentText().trimmed();
        m_transExtraBodyEdit->setPlainText(translator_util::defaultExtraBodyTemplate(p, m));
    });
    connect(ebClearBtn, &QPushButton::clicked, this, [this]() {
        m_transExtraBodyEdit->clear();
    });
    ebTop->addWidget(ebHint, 1);
    ebTop->addWidget(ebFillBtn);
    ebTop->addWidget(ebClearBtn);
    m_transExtraBodyEdit = new QPlainTextEdit(extraBodyWrap);
    m_transExtraBodyEdit->setFixedHeight(92);
    m_transExtraBodyEdit->setStyleSheet(QStringLiteral("font-family: Consolas, \"Courier New\", monospace; font-size: 12px;"));
    m_transExtraBodyEdit->setPlaceholderText(QStringLiteral("留空使用上方默认参数；或输入 JSON 对象，例如 {\"generationConfig\":{\"thinkingConfig\":{\"thinkingLevel\":\"low\"}}}"));
    extraBodyLay->addLayout(ebTop);
    extraBodyLay->addWidget(m_transExtraBodyEdit);

    // System prompt row with reset button
    auto* sysWrap = new QWidget(aiCard);
    auto* sysLay = new QVBoxLayout(sysWrap);
    sysLay->setContentsMargins(0, 0, 0, 0);
    sysLay->setSpacing(4);
    auto* sysTop = new QHBoxLayout();
    sysTop->setContentsMargins(0, 0, 0, 0);
    sysTop->setSpacing(6);
    auto* sysHint = new QLabel(QStringLiteral("变量：{{to}} / {{target_name}} / {{target}}"), sysWrap);
    sysHint->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px;"));
    auto* sysResetBtn = makeMiniBtn(QStringLiteral("恢复角色默认"), sysWrap);
    connect(sysResetBtn, &QPushButton::clicked, this, [this]() {
        const QString presetId = m_transPromptCombo->currentData().toString();
        m_transSystemPromptEdit->setPlainText(translator_util::defaultSystemPromptForPreset(presetId));
    });
    sysTop->addWidget(sysHint, 1);
    sysTop->addWidget(sysResetBtn);
    m_transSystemPromptEdit = new QPlainTextEdit(sysWrap);
    m_transSystemPromptEdit->setFixedHeight(102);
    m_transSystemPromptEdit->setPlaceholderText(QStringLiteral("输入系统提示词；留空则使用当前选中的 AI 专家预设模板"));
    sysLay->addLayout(sysTop);
    sysLay->addWidget(m_transSystemPromptEdit);

    // User prompt row with reset button
    auto* usrWrap = new QWidget(aiCard);
    auto* usrLay = new QVBoxLayout(usrWrap);
    usrLay->setContentsMargins(0, 0, 0, 0);
    usrLay->setSpacing(4);
    auto* usrTop = new QHBoxLayout();
    usrTop->setContentsMargins(0, 0, 0, 0);
    usrTop->setSpacing(6);
    auto* usrHint = new QLabel(QStringLiteral("变量：{{to}} 与 {{text}}（留空直接发原文）"), usrWrap);
    usrHint->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px;"));
    auto* usrResetBtn = makeMiniBtn(QStringLiteral("恢复默认"), usrWrap);
    connect(usrResetBtn, &QPushButton::clicked, this, [this]() {
        m_transUserPromptEdit->setPlainText(translator_util::defaultUserPromptTemplate());
    });
    usrTop->addWidget(usrHint, 1);
    usrTop->addWidget(usrResetBtn);
    m_transUserPromptEdit = new QPlainTextEdit(usrWrap);
    m_transUserPromptEdit->setFixedHeight(66);
    m_transUserPromptEdit->setPlaceholderText(QStringLiteral("Translate to {{to}}:\n\n{{text}}"));
    usrLay->addLayout(usrTop);
    usrLay->addWidget(m_transUserPromptEdit);

    m_transExtraHeadersEdit = new QPlainTextEdit(aiCard);
    m_transExtraHeadersEdit->setFixedHeight(58);
    m_transExtraHeadersEdit->setStyleSheet(QStringLiteral("font-family: Consolas, \"Courier New\", monospace; font-size: 12px;"));
    m_transExtraHeadersEdit->setPlaceholderText(QStringLiteral("可选额外请求头（每行 Header: Value，例如 HTTP-Referer: https://example.com）"));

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
    aiLay->addWidget(makeSettingRow(QStringLiteral("请求体 Extra Body"), extraBodyWrap, aiCard, 136));
    aiLay->addWidget(makeHairline(aiCard));
    aiLay->addWidget(makeSettingRow(QStringLiteral("系统提示词"), sysWrap, aiCard, 146));
    aiLay->addWidget(makeHairline(aiCard));
    aiLay->addWidget(makeSettingRow(QStringLiteral("用户提示词"), usrWrap, aiCard, 110));
    aiLay->addWidget(makeHairline(aiCard));
    aiLay->addWidget(makeSettingRow(QStringLiteral("自定义请求头"), m_transExtraHeadersEdit, aiCard, 74));
    transLay->addWidget(aiCard);

    QFrame* customCard = makeMacCard(pageTrans);
    m_customGroup = customCard;
    auto* custLay = new QVBoxLayout(customCard);
    custLay->setContentsMargins(0, 2, 0, 2);
    custLay->setSpacing(0);
    m_transAuthHeaderEdit = new QLineEdit(customCard);
    m_transAuthHeaderEdit->setFixedHeight(kControlHeight);
    m_transAuthHeaderEdit->setPlaceholderText(QStringLiteral("Authorization: Bearer {{key}}"));
    m_transCustomBodyEdit = new QPlainTextEdit(customCard);
    m_transCustomBodyEdit->setFixedHeight(68);
    m_transCustomBodyEdit->setPlaceholderText(QStringLiteral("支持 {{text_json}} {{text}} {{target}} {{target_name}} {{key}} {{model}}"));
    m_transResultPathEdit = new QLineEdit(customCard);
    m_transResultPathEdit->setFixedHeight(kControlHeight);
    m_transResultPathEdit->setPlaceholderText(QStringLiteral("如 translatedText 或 data.items[0].text"));
    custLay->addWidget(makeSettingRow(QStringLiteral("请求头模板"), m_transAuthHeaderEdit, customCard));
    custLay->addWidget(makeHairline(customCard));
    custLay->addWidget(makeSettingRow(QStringLiteral("JSON Body"), m_transCustomBodyEdit, customCard, 84));
    custLay->addWidget(makeHairline(customCard));
    custLay->addWidget(makeSettingRow(QStringLiteral("译文 JSON 路径"), m_transResultPathEdit, customCard));
    transLay->addWidget(customCard);

    auto* testRow = new QHBoxLayout();
    testRow->setSpacing(10);
    auto* testBtn = new QPushButton(QStringLiteral("测试翻译连接"), pageTrans);
    testBtn->setFixedHeight(kControlHeight);
    connect(testBtn, &QPushButton::clicked, this, &SettingsDialog::testTranslationConnection);
    m_transTestStatus = new QLabel(QStringLiteral("点击按钮可立即发送 \"Hello WhitePin\" 验证当前配置"), pageTrans);
    m_transTestStatus->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px;"));
    m_transTestStatus->setWordWrap(true);
    m_transTestStatus->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    testRow->addWidget(testBtn);
    testRow->addWidget(m_transTestStatus, 1);
    transLay->addLayout(testRow);
    transLay->addStretch(1);

    if (m_translateService) {
        connect(m_translateService, &TranslateService::translateFinished, this,
                [this](quint64 reqId, const TranslateResult& res) {
                    if (reqId != m_testReqId) return;
                    if (!res.error.isEmpty()) {
                        m_transTestStatus->setStyleSheet(QStringLiteral("color: #FF453A; font-size: 11px;"));
                        m_transTestStatus->setText(QStringLiteral("连接失败：%1").arg(res.error));
                    } else {
                        m_transTestStatus->setStyleSheet(QStringLiteral("color: #30D158; font-size: 11px;"));
                        m_transTestStatus->setText(QStringLiteral("测试成功：%1").arg(res.translatedText.left(80)));
                    }
                });
    }

    m_stack->addWidget(wrapScrollPage(pageTrans));

    // =========================================================================
    // Page 3: Record & Save
    // =========================================================================
    auto* pageRec = new QWidget();
    auto* recLay = new QVBoxLayout(pageRec);
    recLay->setSizeConstraint(QLayout::SetMinimumSize);
    recLay->setContentsMargins(0, 0, 8, 12);
    recLay->setSpacing(10);

    recLay->addWidget(makePageTitle(QStringLiteral("录屏与保存"), pageRec));

    auto* saveTitle = new QLabel(QStringLiteral("文件保存"), pageRec);
    saveTitle->setObjectName(QStringLiteral("SectionHeader"));
    recLay->addWidget(saveTitle);

    QFrame* saveCard = makeMacCard(pageRec);
    auto* saveCardLay = new QVBoxLayout(saveCard);
    saveCardLay->setContentsMargins(0, 2, 0, 2);
    saveCardLay->setSpacing(0);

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
    dirLay->addWidget(m_saveDirEdit, 1);
    dirLay->addWidget(browseBtn);

    m_saveFormatCombo = new QComboBox(saveCard);
    configureCombo(m_saveFormatCombo);
    m_saveFormatCombo->addItem(QStringLiteral("PNG (无损 · 支持透明圆角)"), QStringLiteral("png"));
    m_saveFormatCombo->addItem(QStringLiteral("JPEG (高压缩)"), QStringLiteral("jpg"));
    m_saveFormatCombo->addItem(QStringLiteral("BMP (位图)"), QStringLiteral("bmp"));

    m_jpegQualitySpin = new QSpinBox(saveCard);
    m_jpegQualitySpin->setRange(50, 100);
    m_jpegQualitySpin->setSuffix(QStringLiteral("%"));
    m_jpegQualitySpin->setFixedHeight(kControlHeight);

    saveCardLay->addWidget(makeSettingRow(QStringLiteral("默认保存目录"), dirWrap, saveCard));
    saveCardLay->addWidget(makeHairline(saveCard));
    saveCardLay->addWidget(makeSettingRow(QStringLiteral("默认图片格式"), m_saveFormatCombo, saveCard));
    saveCardLay->addWidget(makeHairline(saveCard));
    saveCardLay->addWidget(makeSettingRow(QStringLiteral("JPEG 画质"), m_jpegQualitySpin, saveCard));
    recLay->addWidget(saveCard);

    auto* saveHint = new QLabel(
        QStringLiteral("截图图片（PNG / JPG / BMP）与区域录屏（MP4 / GIF）默认均保存至此目录，浏览时可查看已有视频与图片。"),
        pageRec);
    saveHint->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px; padding: 2px 2px 4px 2px;"));
    saveHint->setWordWrap(true);
    saveHint->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    recLay->addWidget(saveHint);

    auto* recTitle = new QLabel(QStringLiteral("区域录屏默认参数"), pageRec);
    recTitle->setObjectName(QStringLiteral("SectionHeader"));
    recLay->addWidget(recTitle);

    QFrame* recCard = makeMacCard(pageRec);
    auto* recCardLay = new QVBoxLayout(recCard);
    recCardLay->setContentsMargins(0, 2, 0, 2);
    recCardLay->setSpacing(0);

    m_recordFormatCombo = new QComboBox(recCard);
    configureCombo(m_recordFormatCombo);
    m_recordFormatCombo->addItem(QStringLiteral("MP4 (原生 H.264)"), QStringLiteral("mp4"));
    m_recordFormatCombo->addItem(QStringLiteral("GIF 动图"), QStringLiteral("gif"));

    m_recordFpsCombo = new QComboBox(recCard);
    configureCombo(m_recordFpsCombo);
    for (int f : {10, 15, 24, 30}) {
        m_recordFpsCombo->addItem(QStringLiteral("%1 FPS").arg(f), f);
    }

    auto* curWrap = new QWidget(recCard);
    auto* curLay = new QHBoxLayout(curWrap);
    curLay->setContentsMargins(0, 0, 0, 0);
    m_recordCursorSwitch = new MacSwitch(curWrap);
    curLay->addStretch(1);
    curLay->addWidget(m_recordCursorSwitch);

    recCardLay->addWidget(makeSettingRow(QStringLiteral("默认录屏格式"), m_recordFormatCombo, recCard));
    recCardLay->addWidget(makeHairline(recCard));
    recCardLay->addWidget(makeSettingRow(QStringLiteral("默认帧率"), m_recordFpsCombo, recCard));
    recCardLay->addWidget(makeHairline(recCard));
    recCardLay->addWidget(makeSettingRow(QStringLiteral("录屏包含光标"), curWrap, recCard));
    recLay->addWidget(recCard);
    recLay->addStretch(1);

    m_stack->addWidget(wrapScrollPage(pageRec));

    // =========================================================================
    // Page 4: Software Update
    // =========================================================================
    auto* pageUpd = new QWidget();
    auto* updLay = new QVBoxLayout(pageUpd);
    updLay->setSizeConstraint(QLayout::SetMinimumSize);
    updLay->setContentsMargins(0, 0, 8, 12);
    updLay->setSpacing(10);

    updLay->addWidget(makePageTitle(QStringLiteral("软件更新"), pageUpd));

    auto* verTitle = new QLabel(QStringLiteral("版本与更新检查"), pageUpd);
    verTitle->setObjectName(QStringLiteral("SectionHeader"));
    updLay->addWidget(verTitle);

    QFrame* verCard = makeMacCard(pageUpd);
    auto* verCardLay = new QVBoxLayout(verCard);
    verCardLay->setContentsMargins(0, 2, 0, 2);
    verCardLay->setSpacing(0);

    auto* verActionWrap = new QWidget(verCard);
    auto* verActionLay = new QHBoxLayout(verActionWrap);
    verActionLay->setContentsMargins(0, 0, 0, 0);
    verActionLay->setSpacing(8);
    auto* verTextLbl = new QLabel(
        QStringLiteral("WhitePin v%1").arg(updater_util::currentVersion()),
        verActionWrap);
    verTextLbl->setStyleSheet(QStringLiteral("color: #F5F7FC; font-weight: 600;"));
    auto* checkUpdBtn = new QPushButton(QStringLiteral("检查更新..."), verActionWrap);
    checkUpdBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    checkUpdBtn->setFixedHeight(kControlHeight);
    connect(checkUpdBtn, &QPushButton::clicked, this, &SettingsDialog::checkUpdatesRequested);
    auto* whatsNewBtn = new QPushButton(QStringLiteral("本次更新内容"), verActionWrap);
    whatsNewBtn->setFixedHeight(kControlHeight);
    connect(whatsNewBtn, &QPushButton::clicked, this, &SettingsDialog::showWhatsNewRequested);
    verActionLay->addWidget(verTextLbl, 1);
    verActionLay->addWidget(whatsNewBtn);
    verActionLay->addWidget(checkUpdBtn);

    verCardLay->addWidget(makeSettingRow(QStringLiteral("当前版本"), verActionWrap, verCard));
    updLay->addWidget(verCard);

    auto* updPrefTitle = new QLabel(QStringLiteral("更新策略与提醒"), pageUpd);
    updPrefTitle->setObjectName(QStringLiteral("SectionHeader"));
    updLay->addWidget(updPrefTitle);

    QFrame* updPrefCard = makeMacCard(pageUpd);
    auto* updPrefLay = new QVBoxLayout(updPrefCard);
    updPrefLay->setContentsMargins(0, 2, 0, 2);
    updPrefLay->setSpacing(0);

    auto* autoUpdWrap = new QWidget(updPrefCard);
    auto* autoUpdLay = new QHBoxLayout(autoUpdWrap);
    autoUpdLay->setContentsMargins(0, 0, 0, 0);
    m_autoCheckUpdatesSwitch = new MacSwitch(autoUpdWrap);
    connect(m_autoCheckUpdatesSwitch, &QAbstractButton::toggled, this, &SettingsDialog::autoCheckToggled);
    autoUpdLay->addStretch(1);
    autoUpdLay->addWidget(m_autoCheckUpdatesSwitch);

    auto* muteUpdWrap = new QWidget(updPrefCard);
    auto* muteUpdLay = new QHBoxLayout(muteUpdWrap);
    muteUpdLay->setContentsMargins(0, 0, 0, 0);
    m_suppressUpdatePromptsSwitch = new MacSwitch(muteUpdWrap);
    connect(m_suppressUpdatePromptsSwitch, &QAbstractButton::toggled, this, &SettingsDialog::suppressPromptsToggled);
    muteUpdLay->addStretch(1);
    muteUpdLay->addWidget(m_suppressUpdatePromptsSwitch);

    auto* ignoredCtrlWrap = new QWidget(updPrefCard);
    auto* ignoredCtrlLay = new QHBoxLayout(ignoredCtrlWrap);
    ignoredCtrlLay->setContentsMargins(0, 0, 0, 0);
    ignoredCtrlLay->setSpacing(8);
    m_ignoredVersionLabel = new QLabel(ignoredCtrlWrap);
    m_ignoredVersionLabel->setStyleSheet(QStringLiteral("color: #9AA2B2; font-size: 12px;"));
    auto* restoreIgnoredBtn = new QPushButton(QStringLiteral("恢复此版本提醒"), ignoredCtrlWrap);
    restoreIgnoredBtn->setFixedHeight(kControlHeight);
    connect(restoreIgnoredBtn, &QPushButton::clicked, this, [this]() {
        m_ignoredUpdateVersion.clear();
        m_ignoredVersionRow->setVisible(false);
        emit ignoredVersionCleared();
    });
    ignoredCtrlLay->addWidget(m_ignoredVersionLabel, 1);
    ignoredCtrlLay->addWidget(restoreIgnoredBtn);
    m_ignoredVersionRow = makeConditionalRow(QStringLiteral("已忽略版本"), ignoredCtrlWrap, updPrefCard);
    m_ignoredVersionRow->setVisible(false);

    updPrefLay->addWidget(makeSettingRow(QStringLiteral("自动检查更新"), autoUpdWrap, updPrefCard));
    updPrefLay->addWidget(makeHairline(updPrefCard));
    updPrefLay->addWidget(makeSettingRow(QStringLiteral("不提示更新"), muteUpdWrap, updPrefCard));
    updPrefLay->addWidget(m_ignoredVersionRow);
    updLay->addWidget(updPrefCard);

    auto* updHint = new QLabel(
        QStringLiteral("开启“自动检查更新”会在启动后静默检索 GitHub Releases 最新版本；"
                       "发现新版本后支持应用内一键下载、自动替换并重启升级；"
                       "若开启“不提示更新”，则启动时不主动弹出版本或更新内容窗口，您仍可随时在此页或托盘菜单手动检查更新。"),
        pageUpd);
    updHint->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px; padding: 2px 2px 4px 2px;"));
    updHint->setWordWrap(true);
    updHint->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    updLay->addWidget(updHint);
    updLay->addStretch(1);

    m_stack->addWidget(wrapScrollPage(pageUpd));

    connect(m_sidebar, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    m_sidebar->setCurrentRow(0);

    rightLay->addWidget(m_stack, 1);
    rightLay->addWidget(makeHairline(rightPane));

    // Bottom action bar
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
    outer->addLayout(split);

    setSettings(current);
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
        QStringLiteral("图片与视频格式 (*.mp4 *.gif *.mkv *.avi *.mov *.webm *.png *.jpg *.jpeg *.bmp)"),
        QStringLiteral("视频格式 (*.mp4 *.gif *.mkv *.avi *.mov *.webm)"),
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
        applyWin11DarkWindowChrome(this, theme::kBgCanvas, QColor(52, 56, 68));
    }
    activateAppForDialog(this);
    refreshPlatformPermissionSummary();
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
    const bool isFreeNoKey = (p == QLatin1String("google_free"));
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
    m_aiTitleLabel->setVisible(showPrompt);
    m_aiGroup->setVisible(showPrompt);
    m_customGroup->setVisible(showCustom);

    m_transHintLabel->setText(preset ? preset->hint : QString());
}

void SettingsDialog::testTranslationConnection() {
    if (!m_translateService) {
        m_transTestStatus->setStyleSheet(QStringLiteral("color: #FF453A; font-size: 11px;"));
        m_transTestStatus->setText(QStringLiteral("内部翻译服务未就绪"));
        return;
    }
    m_transTestStatus->setStyleSheet(QStringLiteral("color: #0A84FF; font-size: 11px;"));
    m_transTestStatus->setText(QStringLiteral("正在测试连接..."));
    const TranslateConfig cfg = TranslateConfig::fromSettings(currentSettings());
    m_testReqId = m_translateService->translateAsync(cfg, QStringLiteral("Hello WhitePin"));
}

void SettingsDialog::setSettings(const AppSettings& s) {
    m_hkCapture->setKeySequence(QKeySequence::fromString(s.hotkeyCapture, QKeySequence::PortableText));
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
    m_autostartSwitch->setChecked(s.autostart);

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

    const int rFmtIdx = m_recordFormatCombo->findData(s.recordFormat);
    m_recordFormatCombo->setCurrentIndex(rFmtIdx >= 0 ? rFmtIdx : 0);
    const int rFpsIdx = m_recordFpsCombo->findData(s.recordFps);
    m_recordFpsCombo->setCurrentIndex(rFpsIdx >= 0 ? rFpsIdx : 1);
    m_recordCursorSwitch->setChecked(s.recordCursor);

    m_cachedLastSeenVersion = s.lastSeenVersion;
    syncUpdatePreferences(s.autoCheckUpdates, s.suppressUpdatePrompts, s.ignoredUpdateVersion);
}

AppSettings SettingsDialog::currentSettings() const {
    AppSettings s;
    s.hotkeyCapture = m_hkCapture->keySequence().toString(QKeySequence::PortableText);
    s.hotkeyPin = m_hkPin->keySequence().toString(QKeySequence::PortableText);
    s.hotkeyTogglePins = m_hkTogglePins->keySequence().toString(QKeySequence::PortableText);
    s.hotkeyDisableClickThrough = m_hkDisableCt->keySequence().toString(QKeySequence::PortableText);

    s.captureCornerRadius = m_cornerRadiusSpin->value();
    s.pinDoubleClickAction = m_doubleClickCombo->currentData().toString();
    s.ocrLanguage = m_ocrLangCombo->currentData().toString();
    s.autostart = m_autostartSwitch->isChecked();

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

    s.recordFormat = m_recordFormatCombo->currentData().toString();
    s.recordFps = m_recordFpsCombo->currentData().toInt();
    s.recordCursor = m_recordCursorSwitch->isChecked();

    s.autoCheckUpdates = m_autoCheckUpdatesSwitch->isChecked();
    s.suppressUpdatePrompts = m_suppressUpdatePromptsSwitch->isChecked();
    s.ignoredUpdateVersion = m_ignoredUpdateVersion;
    s.lastSeenVersion = m_cachedLastSeenVersion;
    return s;
}
