#include "capture/capture_toolbar.h"

#include "ui/glass_controls.h"
#include "ui/theme.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLayout>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QSizePolicy>
#include <QSpacerItem>
#include <QVBoxLayout>
#include <algorithm>

namespace {

constexpr int kButtonSize = 35;
constexpr int kIconSize = 22;
constexpr qreal kToolbarRadius = 9.0;
constexpr qreal kButtonRadius = 6.5;

QFrame* makeDivider(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFixedSize(1, 22);
    line->setStyleSheet(QStringLiteral("background-color: rgba(255, 255, 255, 26);"));
    return line;
}

}  // namespace

CaptureToolbar::CaptureToolbar(Mode mode, QWidget* parent, bool floatingWindow)
    : QWidget(parent), m_mode(mode), m_floatingWindow(floatingWindow) {
    if (m_floatingWindow) {
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
    }
    setAttribute(Qt::WA_TranslucentBackground, true);

    m_paletteColors = {
        QColor(255, 59, 48),   // Red
        QColor(255, 149, 0),   // Orange
        QColor(255, 204, 0),   // Yellow
        QColor(52, 199, 89),   // Green
        QColor(50, 173, 230),  // Cyan
        QColor(0, 122, 255),   // Blue
        QColor(175, 82, 222),  // Purple
        QColor(255, 255, 255), // White
        QColor(28, 28, 30)     // Charcoal
    };
    m_style.color = m_paletteColors.first();
    m_style.strokeWidth = 3;
    m_style.fontSize = 18;
    m_style.mosaicBlockSize = 10;

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    // Row 1: main toolbar rounded container
    m_mainPanel = new GlassPanelWidget(kToolbarRadius, this);
    m_mainPanel->setObjectName(QStringLiteral("ToolbarMainPanel"));
    auto* mainLay = new QHBoxLayout(m_mainPanel);
    mainLay->setContentsMargins(9, 7, 9, 7);
    mainLay->setSpacing(2);

    const struct ToolDef {
        ToolType type;
        IconId icon;
        const char* tip;
    } kTools[] = {
        {ToolType::Rect, IconId::Rect, "矩形"},
        {ToolType::Ellipse, IconId::Ellipse, "椭圆"},
        {ToolType::Arrow, IconId::Arrow, "箭头"},
        {ToolType::Brush, IconId::Brush, "画笔"},
        {ToolType::Highlighter, IconId::Highlighter, "荧光笔"},
        {ToolType::Mosaic, IconId::Mosaic, "马赛克"},
        {ToolType::Blur, IconId::Blur, "模糊"},
        {ToolType::NumberBadge, IconId::Number, "序号标注"},
        {ToolType::Text, IconId::Text, "文字"},
    };

    for (const auto& td : kTools) {
        auto* btn = addToolButton(td.icon, QString::fromUtf8(td.tip), td.type);
        mainLay->addWidget(btn);
    }

    mainLay->addSpacing(3);
    mainLay->addWidget(makeDivider(m_mainPanel));
    mainLay->addSpacing(3);

    m_undoBtn = addActionButton(IconId::Undo, QStringLiteral("撤销 (Ctrl+Z)"));
    m_redoBtn = addActionButton(IconId::Redo, QStringLiteral("重做 (Ctrl+Y)"));
    m_undoBtn->setEnabled(false);
    m_redoBtn->setEnabled(false);
    connect(m_undoBtn, &QToolButton::clicked, this, &CaptureToolbar::undoClicked);
    connect(m_redoBtn, &QToolButton::clicked, this, &CaptureToolbar::redoClicked);
    mainLay->addWidget(m_undoBtn);
    mainLay->addWidget(m_redoBtn);

    mainLay->addSpacing(3);
    mainLay->addWidget(makeDivider(m_mainPanel));
    mainLay->addSpacing(3);

    if (m_mode == Mode::Capture) {
        auto* ocrBtn = addActionButton(IconId::Ocr, QStringLiteral("识别文字 OCR (O)"), theme::kAccent);
        m_transBtn = addActionButton(
            IconId::Translate,
            QStringLiteral("智能翻译 (左键/T 默认 · 右键/Shift+T 切换覆盖/弹窗)"),
            theme::kAccent);
        m_transBtn->installEventFilter(this);
        auto* scrollBtn = addActionButton(IconId::ScrollCapture, QStringLiteral("滚动长截图"));
        auto* recBtn = addActionButton(IconId::Record, QStringLiteral("录制选区视频/GIF"), theme::kDanger);
        auto* pinBtn = addActionButton(IconId::Pin, QStringLiteral("贴图到桌面 (Ctrl+T / F3)"));
        auto* saveBtn = addActionButton(IconId::Save, QStringLiteral("保存图片 (Ctrl+S)"));
        auto* copyBtn = addActionButton(IconId::Check, QStringLiteral("完成并复制 (Enter / 双击)"), QColor(74, 222, 128));
        auto* closeBtn = addActionButton(IconId::Close, QStringLiteral("退出截图 (Esc)"), theme::kDanger);
        closeBtn->setDangerHover(true);

        connect(ocrBtn, &QToolButton::clicked, this, &CaptureToolbar::ocrClicked);
        connect(m_transBtn, &QToolButton::clicked, this, &CaptureToolbar::translateClicked);
        connect(scrollBtn, &QToolButton::clicked, this, &CaptureToolbar::scrollCaptureClicked);
        connect(recBtn, &QToolButton::clicked, this, &CaptureToolbar::recordClicked);
        connect(pinBtn, &QToolButton::clicked, this, &CaptureToolbar::pinClicked);
        connect(saveBtn, &QToolButton::clicked, this, &CaptureToolbar::saveClicked);
        connect(copyBtn, &QToolButton::clicked, this, &CaptureToolbar::copyClicked);
        connect(closeBtn, &QToolButton::clicked, this, &CaptureToolbar::closeClicked);

        m_cornerBtn = new GlassToolButton(m_mainPanel);
        m_cornerBtn->setPillTextMode(true);
        m_cornerBtn->setCheckable(true);
        m_cornerBtn->setCornerRadius(kButtonRadius);
        m_cornerBtn->setCustomPaddingX(10);
        m_cornerBtn->setFixedHeight(30);
        m_cornerBtn->setToolTip(QStringLiteral("截图圆角（点击切换 0/8/12/16/24 px，可在偏好设置微调）"));
        connect(m_cornerBtn, &QToolButton::clicked, this, [this]() {
            static constexpr int kPresets[] = {0, 8, 12, 16, 24};
            int nextRadius = 0;
            for (int preset : kPresets) {
                if (preset > m_cornerRadius) {
                    nextRadius = preset;
                    break;
                }
            }
            setCornerRadius(nextRadius);
            emit cornerRadiusChanged(m_cornerRadius);
        });

        mainLay->addWidget(ocrBtn);
        mainLay->addWidget(m_transBtn);
        mainLay->addWidget(scrollBtn);
        mainLay->addWidget(recBtn);
        mainLay->addWidget(m_cornerBtn);
        mainLay->addWidget(makeDivider(m_mainPanel));
        mainLay->addWidget(pinBtn);
        mainLay->addWidget(saveBtn);
        mainLay->addWidget(copyBtn);
        mainLay->addWidget(closeBtn);
    } else {
        auto* doneBtn = addActionButton(IconId::Check, QStringLiteral("完成标注"), QColor(74, 222, 128));
        connect(doneBtn, &QToolButton::clicked, this, &CaptureToolbar::closeClicked);
        mainLay->addWidget(doneBtn);
    }

    root->addWidget(m_mainPanel);

    // Row 2: independent content-sized rounded sub-panel aligned under active tool
    auto* subWrapLay = new QHBoxLayout();
    subWrapLay->setContentsMargins(0, 0, 0, 0);
    subWrapLay->setSpacing(0);
    m_styleIndentSpacer = new QSpacerItem(0, 0, QSizePolicy::Fixed, QSizePolicy::Fixed);
    subWrapLay->addItem(m_styleIndentSpacer);

    m_stylePanel = new GlassPanelWidget(kToolbarRadius, this);
    m_stylePanel->setObjectName(QStringLiteral("ToolbarStylePanel"));
    m_stylePanel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto* styleLay = new QHBoxLayout(m_stylePanel);
    styleLay->setContentsMargins(10, 7, 10, 7);
    styleLay->setSpacing(7);
    styleLay->setSizeConstraint(QLayout::SetFixedSize);

    const int dotSizes[3] = {6, 10, 15};
    const int widths[3] = {2, 4, 7};
    const int fontSizes[3] = {15, 20, 28};
    const int blockSizes[3] = {7, 11, 16};

    for (int i = 0; i < 3; ++i) {
        auto* sb = new DotSizeButton(dotSizes[i], m_stylePanel);
        sb->setToolTip(i == 0 ? QStringLiteral("细") : (i == 1 ? QStringLiteral("中") : QStringLiteral("粗")));
        connect(sb, &QPushButton::clicked, this, [this, i, widths, fontSizes, blockSizes]() {
            m_sizeIndex = i;
            m_style.strokeWidth = widths[i];
            m_style.fontSize = fontSizes[i];
            m_style.mosaicBlockSize = blockSizes[i];
            updateStyleButtonHighlights();
            emit styleChanged(m_style);
        });
        m_sizeButtons.push_back(sb);
        styleLay->addWidget(sb);
    }

    auto* div1 = makeDivider(m_stylePanel);
    div1->setObjectName(QStringLiteral("StyleColorDivider"));
    styleLay->addWidget(div1);

    for (int i = 0; i < m_paletteColors.size(); ++i) {
        const QColor c = m_paletteColors[i];
        auto* cb = new ColorSwatchButton(c, m_stylePanel);
        cb->setToolTip(c.name().toUpper());
        connect(cb, &QPushButton::clicked, this, [this, c]() {
            m_style.color = c;
            updateStyleButtonHighlights();
            emit styleChanged(m_style);
        });
        m_colorButtons.push_back(cb);
        styleLay->addWidget(cb);
    }

    m_fillToggleBtn = new GlassToolButton(m_stylePanel);
    m_fillToggleBtn->setPillTextMode(true);
    m_fillToggleBtn->setCheckable(true);
    m_fillToggleBtn->setCornerRadius(6.0);
    m_fillToggleBtn->setCustomPaddingX(10);
    m_fillToggleBtn->setText(QStringLiteral("填充"));
    m_fillToggleBtn->setFixedHeight(28);
    connect(m_fillToggleBtn, &QToolButton::toggled, this, [this](bool on) {
        m_style.filled = on;
        updateStyleButtonHighlights();
        emit styleChanged(m_style);
    });
    styleLay->addWidget(m_fillToggleBtn);

    m_mosaicModeBtn = new GlassToolButton(m_stylePanel);
    m_mosaicModeBtn->setPillTextMode(true);
    m_mosaicModeBtn->setCheckable(true);
    m_mosaicModeBtn->setCornerRadius(6.0);
    m_mosaicModeBtn->setCustomPaddingX(10);
    m_mosaicModeBtn->setText(QStringLiteral("涂抹"));
    m_mosaicModeBtn->setToolTip(QStringLiteral("切换矩形框选或画笔涂抹马赛克/模糊"));
    m_mosaicModeBtn->setFixedHeight(28);
    connect(m_mosaicModeBtn, &QToolButton::toggled, this, [this](bool on) {
        m_strokeMosaic = on;
        updateStyleButtonHighlights();
        emit strokeMosaicChanged(on);
    });
    styleLay->addWidget(m_mosaicModeBtn);

    subWrapLay->addWidget(m_stylePanel);
    subWrapLay->addStretch(1);
    root->addLayout(subWrapLay);

    updateToolIcons();
    updateStyleButtonHighlights();
    updateCornerButton();
    updateStyleBarVisibility();
    adjustSize();
}

bool CaptureToolbar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_transBtn &&
        (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease)) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::RightButton) {
            if (event->type() == QEvent::MouseButtonRelease && m_transBtn->rect().contains(me->pos())) {
                emit translateAlternateClicked();
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

QWidget* CaptureToolbar::mainPanel() const {
    return m_mainPanel;
}

QWidget* CaptureToolbar::stylePanel() const {
    return m_stylePanel;
}

bool CaptureToolbar::containsPanelPoint(const QPoint& toolbarLocalPos) const {
    if (m_mainPanel && m_mainPanel->isVisibleTo(this) && m_mainPanel->geometry().contains(toolbarLocalPos)) {
        return true;
    }
    if (m_stylePanel && m_stylePanel->isVisibleTo(this) && m_stylePanel->geometry().contains(toolbarLocalPos)) {
        return true;
    }
    return false;
}

void CaptureToolbar::setBackdropSource(
    const QImage* blurredBackdrop,
    const QSize& logicalCanvasSize,
    const QWidget* owner) {
    if (m_mainPanel) m_mainPanel->setBackdropSource(blurredBackdrop, logicalCanvasSize, owner);
    if (m_stylePanel) m_stylePanel->setBackdropSource(blurredBackdrop, logicalCanvasSize, owner);
}

GlassToolButton* CaptureToolbar::addToolButton(IconId icon, const QString& tooltip, ToolType tool) {
    auto* btn = new GlassToolButton(m_mainPanel);
    btn->setFixedSize(kButtonSize, kButtonSize);
    btn->setCornerRadius(kButtonRadius);
    btn->setCheckable(true);
    btn->setToolTip(tooltip);
    btn->setIconSize(QSize(kIconSize, kIconSize));
    connect(btn, &QToolButton::clicked, this, [this, tool]() {
        setActiveTool(m_activeTool == tool ? ToolType::Select : tool);
        emit toolChanged(m_activeTool);
    });
    m_toolButtons.insert(static_cast<int>(tool), btn);
    m_toolIcons.insert(static_cast<int>(tool), icon);
    return btn;
}

GlassToolButton* CaptureToolbar::addActionButton(IconId icon, const QString& tooltip, const QColor& tint) {
    auto* btn = new GlassToolButton(m_mainPanel);
    btn->setFixedSize(kButtonSize, kButtonSize);
    btn->setCornerRadius(kButtonRadius);
    btn->setToolTip(tooltip);
    btn->setIconSize(QSize(kIconSize, kIconSize));
    btn->setIcon(makeIcon(icon, tint, kIconSize));
    return btn;
}

void CaptureToolbar::setActiveTool(ToolType tool) {
    m_activeTool = tool;
    for (auto it = m_toolButtons.begin(); it != m_toolButtons.end(); ++it) {
        it.value()->setChecked(it.key() == static_cast<int>(tool));
    }
    updateToolIcons();
    updateStyleButtonHighlights();
    updateStyleBarVisibility();
    adjustSize();
}

void CaptureToolbar::setUndoRedoEnabled(bool canUndo, bool canRedo) {
    if (m_undoBtn) m_undoBtn->setEnabled(canUndo);
    if (m_redoBtn) m_redoBtn->setEnabled(canRedo);
}

void CaptureToolbar::setCornerRadius(int radiusPx) {
    m_cornerRadius = std::clamp(radiusPx, 0, 48);
    updateCornerButton();
    if (m_mainPanel) m_mainPanel->adjustSize();
    alignSubPanel();
    adjustSize();
}

void CaptureToolbar::updateCornerButton() {
    if (!m_cornerBtn) return;
    const bool active = (m_cornerRadius > 0);
    m_cornerBtn->setChecked(active);
    m_cornerBtn->setText(active ? QStringLiteral("R%1").arg(m_cornerRadius) : QStringLiteral("圆角"));
    m_cornerBtn->setMinimumWidth(active ? 46 : 52);
    m_cornerBtn->updateGeometry();
    m_cornerBtn->update();
}

void CaptureToolbar::updateToolIcons() {
    for (auto it = m_toolButtons.begin(); it != m_toolButtons.end(); ++it) {
        const bool active = (it.key() == static_cast<int>(m_activeTool));
        const IconId icon = m_toolIcons.value(it.key());
        it.value()->setIcon(makeIcon(icon, active ? Qt::white : QColor(232, 234, 242), kIconSize));
    }
}

void CaptureToolbar::alignSubPanel() {
    if (!m_mainPanel || !m_stylePanel || !m_styleIndentSpacer) return;
    if (!m_stylePanel->isVisibleTo(this) && m_activeTool == ToolType::Select) {
        m_styleIndentSpacer->changeSize(0, 0, QSizePolicy::Fixed, QSizePolicy::Fixed);
        if (layout()) layout()->invalidate();
        return;
    }

    m_mainPanel->adjustSize();
    m_stylePanel->adjustSize();
    const int mainW = m_mainPanel->sizeHint().width();
    const int subW = m_stylePanel->sizeHint().width();

    int btnCenterX = subW / 2;
    if (QToolButton* activeBtn = m_toolButtons.value(static_cast<int>(m_activeTool), nullptr)) {
        const int posX = activeBtn->geometry().center().x();
        if (posX > 0) btnCenterX = posX;
    }

    const int indent = std::clamp(btnCenterX - subW / 2, 0, std::max(0, mainW - subW));
    m_styleIndentSpacer->changeSize(indent, 0, QSizePolicy::Fixed, QSizePolicy::Fixed);
    if (layout()) layout()->invalidate();
}

void CaptureToolbar::updateStyleBarVisibility() {
    const bool showStyle = (m_activeTool != ToolType::Select);
    m_stylePanel->setVisible(showStyle);

    const bool isShape = (m_activeTool == ToolType::Rect || m_activeTool == ToolType::Ellipse);
    const bool isPixel = (m_activeTool == ToolType::Mosaic || m_activeTool == ToolType::Blur);
    m_fillToggleBtn->setVisible(isShape);
    m_mosaicModeBtn->setVisible(isPixel);
    for (auto* cb : m_colorButtons) {
        cb->setVisible(!isPixel);
    }

    if (m_stylePanel->layout()) {
        m_stylePanel->layout()->invalidate();
    }
    m_stylePanel->adjustSize();
    alignSubPanel();
    if (layout()) layout()->activate();
    adjustSize();
}

void CaptureToolbar::updateStyleButtonHighlights() {
    for (int i = 0; i < m_sizeButtons.size(); ++i) {
        m_sizeButtons[i]->setSelected(i == m_sizeIndex);
    }

    for (int i = 0; i < m_colorButtons.size(); ++i) {
        m_colorButtons[i]->setSelected(m_paletteColors[i] == m_style.color);
    }

    if (m_fillToggleBtn) m_fillToggleBtn->update();
    if (m_mosaicModeBtn) m_mosaicModeBtn->update();
}

void CaptureToolbar::positionNear(const QRect& selectionRect, const QRect& boundsRect) {
    alignSubPanel();
    adjustSize();
    const QSize sz = sizeHint();
    constexpr int kGap = 12;

    int x = selectionRect.right() - sz.width() + 1;
    x = std::clamp(x, boundsRect.left() + 8, std::max(boundsRect.left() + 8, boundsRect.right() - sz.width() - 8));

    int y = selectionRect.bottom() + kGap;
    if (y + sz.height() > boundsRect.bottom() - 8) {
        const int aboveY = selectionRect.top() - sz.height() - kGap;
        if (aboveY >= boundsRect.top() + 8) {
            y = aboveY;
        } else {
            y = std::clamp(selectionRect.bottom() - sz.height() - 10,
                           boundsRect.top() + 8,
                           std::max(boundsRect.top() + 8, boundsRect.bottom() - sz.height() - 8));
        }
    }

    move(x, y);
    if (m_mainPanel) m_mainPanel->update();
    if (m_stylePanel) m_stylePanel->update();
}

void CaptureToolbar::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    if (m_mainPanel) m_mainPanel->update();
    if (m_stylePanel) m_stylePanel->update();
}

void CaptureToolbar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
}
