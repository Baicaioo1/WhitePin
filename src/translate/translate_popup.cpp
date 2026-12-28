#include "translate/translate_popup.h"

#include "platform/win_window_style.h"
#include "ui/glass_controls.h"
#include "ui/icon_factory.h"
#include "ui/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCursor>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

TranslatePopup::TranslatePopup(TranslateService* service, QWidget* parent)
    : QWidget(parent), m_service(service) {
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setMouseTracking(true);
    resize(600, 500);
    setMinimumSize(440, 360);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 12, 16, 14);
    root->setSpacing(9);

    // Header
    m_headerBar = new QWidget(this);
    auto* hlay = new QHBoxLayout(m_headerBar);
    hlay->setContentsMargins(0, 0, 0, 0);
    hlay->setSpacing(8);

    auto* iconLbl = new QLabel(m_headerBar);
    iconLbl->setPixmap(makeIconPixmap(IconId::Translate, theme::kAccent, 16));
    auto* titleLbl = new QLabel(QStringLiteral("WhitePin 翻译"), m_headerBar);
    titleLbl->setStyleSheet(QStringLiteral("color: #F5F7FC; font-weight: 600; font-size: 13.5px;"));

    m_langCombo = new QComboBox(m_headerBar);
    for (const auto& pair : translator_util::supportedTargetLanguages()) {
        m_langCombo->addItem(pair.second, pair.first);
    }
    m_langCombo->setStyleSheet(QStringLiteral(
        "QComboBox { background: rgba(255,255,255,14); color: #F4F4F8; border: 1px solid rgba(255,255,255,24); border-radius: 5px; padding: 3px 22px 3px 9px; font-size: 12.5px; outline: none; }"
        "QComboBox::drop-down { border: none; width: 18px; background: transparent; }"
        "QComboBox::down-arrow { image: url(:/chevron_down.png); width: 10px; height: 10px; }"
        "QComboBoxPrivateContainer { background: transparent; border: none; }"
        "QComboBox QAbstractItemView { background: #1E1E23; color: #F4F4F8; border: 1px solid #34343B; border-radius: 5px; outline: none; selection-background-color: #0A84FF; }"));
    theme::polishDarkCombo(m_langCombo);
    connect(m_langCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_config.targetLang = m_langCombo->currentData().toString();
        if (!m_sourceEdit->toPlainText().trimmed().isEmpty()) {
            triggerTranslate();
        }
    });

    auto* cfgBtn = new GlassToolButton(m_headerBar);
    cfgBtn->setIcon(makeIcon(IconId::Settings, QColor(214, 216, 224), 15));
    cfgBtn->setIconSize(QSize(15, 15));
    cfgBtn->setFixedSize(26, 26);
    cfgBtn->setCornerRadius(5.5);
    cfgBtn->setToolTip(QStringLiteral("配置翻译 API 接口"));
    connect(cfgBtn, &QToolButton::clicked, this, &TranslatePopup::openSettingsRequested);

    auto* closeBtn = new GlassToolButton(m_headerBar);
    closeBtn->setIcon(makeIcon(IconId::Close, QColor(214, 216, 224), 14));
    closeBtn->setIconSize(QSize(14, 14));
    closeBtn->setFixedSize(26, 26);
    closeBtn->setCornerRadius(5.5);
    closeBtn->setDangerHover(true);
    closeBtn->setToolTip(QStringLiteral("关闭 (Esc)"));
    connect(closeBtn, &QToolButton::clicked, this, &QWidget::hide);

    hlay->addWidget(iconLbl);
    hlay->addWidget(titleLbl);
    hlay->addStretch(1);
    auto* toLbl = new QLabel(QStringLiteral("译为"), m_headerBar);
    toLbl->setStyleSheet(QStringLiteral("color: #9CA6BC; font-size: 12px;"));
    hlay->addWidget(toLbl);
    hlay->addWidget(m_langCombo);
    hlay->addWidget(cfgBtn);
    hlay->addWidget(closeBtn);
    root->addWidget(m_headerBar);

    const QString editQss = QStringLiteral(
        "QPlainTextEdit { background: rgba(18, 18, 22, 188); color: #F4F4F8; border: 1px solid rgba(255, 255, 255, 22); "
        "border-radius: 6px; padding: 8px 10px; font-family: \"-apple-system\", \"PingFang SC\", \"Microsoft YaHei UI\", sans-serif; font-size: 14px; outline: none; selection-background-color: #0A84FF; }"
        "QPlainTextEdit:focus { border-color: #0A84FF; }");

    auto* srcLbl = new QLabel(QStringLiteral("原文（Ctrl+Enter 重新翻译 · 边缘可拖拽调窗）"), this);
    srcLbl->setStyleSheet(QStringLiteral("color: #96A0B6; font-size: 11.5px;"));
    root->addWidget(srcLbl);

    m_sourceEdit = new QPlainTextEdit(this);
    m_sourceEdit->setStyleSheet(editQss);
    m_sourceEdit->installEventFilter(this);
    root->addWidget(m_sourceEdit, 2);

    m_statusLabel = new QLabel(QStringLiteral("就绪"), this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #0A84FF; font-size: 12px;"));
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    m_resultEdit = new QPlainTextEdit(this);
    m_resultEdit->setStyleSheet(editQss);
    m_resultEdit->setReadOnly(true);
    m_resultEdit->setPlaceholderText(QStringLiteral("译文将显示在这里..."));
    m_resultEdit->installEventFilter(this);
    root->addWidget(m_resultEdit, 3);

    // Footer buttons
    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);

    auto makeBtn = [&](const QString& txt, bool primary) {
        auto* b = new GlassActionButton(
            txt,
            primary ? GlassActionButton::Variant::Primary : GlassActionButton::Variant::Neutral,
            this);
        b->setCornerRadius(6.0);
        b->setPadding(13, 5);
        return b;
    };

    auto* reBtn = makeBtn(QStringLiteral("翻译"), false);
    m_overlayBtn = makeBtn(QStringLiteral("覆盖译图"), false);
    m_compareBtn = makeBtn(QStringLiteral("对照译图"), false);
    m_overlayBtn->setVisible(false);
    m_compareBtn->setVisible(false);
    m_copyBtn = makeBtn(QStringLiteral("复制译文"), true);
    m_pinBtn = makeBtn(QStringLiteral("贴图译文"), false);

    connect(reBtn, &QPushButton::clicked, this, &TranslatePopup::triggerTranslate);
    connect(m_overlayBtn, &QPushButton::clicked, this, [this]() {
        if (!m_switchSourceImage.isNull()) {
            const QImage img = m_switchSourceImage;
            const double dpr = m_switchSourceDpr;
            hide();
            emit switchToOverlayRequested(img, dpr);
        }
    });
    connect(m_compareBtn, &QPushButton::clicked, this, [this]() {
        if (!m_switchSourceImage.isNull()) {
            const QImage img = m_switchSourceImage;
            const double dpr = m_switchSourceDpr;
            hide();
            emit switchToCompareRequested(img, dpr);
        }
    });
    connect(m_copyBtn, &QPushButton::clicked, this, [this]() {
        const QString out = m_resultEdit->toPlainText().trimmed();
        if (!out.isEmpty()) {
            QApplication::clipboard()->setText(out);
            m_statusLabel->setStyleSheet(QStringLiteral("color: #4ADE80; font-size: 12px;"));
            m_statusLabel->setText(QStringLiteral("已复制译文到剪贴板"));
        }
    });
    connect(m_pinBtn, &QPushButton::clicked, this, [this]() {
        const QString out = m_resultEdit->toPlainText().trimmed();
        if (!out.isEmpty()) {
            emit pinTextRequested(out);
        }
    });

    footer->addWidget(reBtn);
    footer->addWidget(m_overlayBtn);
    footer->addWidget(m_compareBtn);
    footer->addStretch(1);
    footer->addWidget(m_pinBtn);
    footer->addWidget(m_copyBtn);
    root->addLayout(footer);

    if (m_service) {
        connect(m_service, &TranslateService::translateFinished, this,
                [this](quint64 reqId, const TranslateResult& res) {
                    if (reqId != m_activeReqId) return;
                    if (!res.error.isEmpty()) {
                        m_statusLabel->setStyleSheet(QStringLiteral("color: #F87171; font-size: 12px;"));
                        m_statusLabel->setText(res.error);
                        m_resultEdit->clear();
                    } else {
                        m_statusLabel->setStyleSheet(QStringLiteral("color: #4ADE80; font-size: 12px;"));
                        const QString svcLabel = !m_config.serviceName.isEmpty() ? m_config.serviceName : m_config.provider;
                        m_statusLabel->setText(QStringLiteral("翻译完成 (%1)").arg(svcLabel));
                        m_resultEdit->setPlainText(res.translatedText);
                    }
                });
    }
}

void TranslatePopup::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!m_styled) {
        m_styled = true;
        applyWin11RoundedCorners(this, true, QColor(255, 255, 255, 26));
    }
}

void TranslatePopup::hideEvent(QHideEvent* event) {
    m_dragPressed = false;
    m_dragging = false;
    m_resizeEdges = {};
    QWidget::hideEvent(event);
}

Qt::Edges TranslatePopup::hitTestResizeEdges(const QPoint& pt) const {
    constexpr int kEdge = 8;
    constexpr int kCorner = 15;
    Qt::Edges edges;
    if (pt.x() <= kEdge) edges |= Qt::LeftEdge;
    else if (pt.x() >= width() - kEdge) edges |= Qt::RightEdge;
    if (pt.y() <= kEdge) edges |= Qt::TopEdge;
    else if (pt.y() >= height() - kEdge) edges |= Qt::BottomEdge;
    if (pt.x() >= width() - kCorner && pt.y() >= height() - kCorner) {
        edges |= (Qt::RightEdge | Qt::BottomEdge);
    }
    return edges;
}

void TranslatePopup::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    theme::paintMacGlassPanel(p, rect(), 10.0);
    p.setPen(QPen(QColor(255, 255, 255, 72), 1.2));
    p.drawLine(width() - 12, height() - 5, width() - 5, height() - 12);
    p.drawLine(width() - 8, height() - 5, width() - 5, height() - 8);
}

void TranslatePopup::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const Qt::Edges edges = hitTestResizeEdges(event->pos());
        if (edges != Qt::Edges{}) {
            m_resizeEdges = edges;
            m_resizePressGlobal = event->globalPosition().toPoint();
            m_resizeInitialGeom = geometry();
            return;
        }
        if (event->position().y() <= 44) {
            m_dragPressed = true;
            m_dragging = false;
            m_dragPressGlobal = event->globalPosition();
            m_dragInitialPos = frameGeometry().topLeft();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void TranslatePopup::mouseMoveEvent(QMouseEvent* event) {
    if (m_resizeEdges != Qt::Edges{}) {
        if (!(event->buttons() & Qt::LeftButton)) {
            m_resizeEdges = {};
            return;
        }
        const QPoint d = event->globalPosition().toPoint() - m_resizePressGlobal;
        QRect g = m_resizeInitialGeom;
        const int minW = minimumWidth();
        const int minH = minimumHeight();
        if (m_resizeEdges & Qt::LeftEdge) {
            const int maxLeft = g.right() - minW + 1;
            g.setLeft(std::min(maxLeft, g.left() + d.x()));
        }
        if (m_resizeEdges & Qt::RightEdge) {
            g.setRight(std::max(g.left() + minW - 1, g.right() + d.x()));
        }
        if (m_resizeEdges & Qt::TopEdge) {
            const int maxTop = g.bottom() - minH + 1;
            g.setTop(std::min(maxTop, g.top() + d.y()));
        }
        if (m_resizeEdges & Qt::BottomEdge) {
            g.setBottom(std::max(g.top() + minH - 1, g.bottom() + d.y()));
        }
        setGeometry(g);
        return;
    }
    if (m_dragPressed || m_dragging) {
        if (!(event->buttons() & Qt::LeftButton)) {
            m_dragPressed = false;
            m_dragging = false;
            return;
        }
        const QPointF delta = event->globalPosition() - m_dragPressGlobal;
        if (!m_dragging && std::hypot(delta.x(), delta.y()) < 3.0) {
            return;
        }
        m_dragging = true;
        move(m_dragInitialPos + delta.toPoint());
        return;
    }

    const Qt::Edges hoverEdges = hitTestResizeEdges(event->pos());
    if (hoverEdges == (Qt::LeftEdge | Qt::TopEdge) || hoverEdges == (Qt::RightEdge | Qt::BottomEdge)) {
        setCursor(Qt::SizeFDiagCursor);
    } else if (hoverEdges == (Qt::RightEdge | Qt::TopEdge) || hoverEdges == (Qt::LeftEdge | Qt::BottomEdge)) {
        setCursor(Qt::SizeBDiagCursor);
    } else if (hoverEdges & (Qt::LeftEdge | Qt::RightEdge)) {
        setCursor(Qt::SizeHorCursor);
    } else if (hoverEdges & (Qt::TopEdge | Qt::BottomEdge)) {
        setCursor(Qt::SizeVerCursor);
    } else {
        unsetCursor();
    }
    QWidget::mouseMoveEvent(event);
}

void TranslatePopup::mouseReleaseEvent(QMouseEvent* event) {
    m_dragPressed = false;
    m_dragging = false;
    m_resizeEdges = {};
    QWidget::mouseReleaseEvent(event);
}

void TranslatePopup::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool TranslatePopup::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == m_sourceEdit || watched == m_resultEdit) && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (watched == m_sourceEdit && (ke->modifiers() & Qt::ControlModifier) &&
            (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)) {
            triggerTranslate();
            return true;
        }
        if (ke->key() == Qt::Key_Escape) {
            hide();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void TranslatePopup::updateConfig(const TranslateConfig& cfg) {
    m_config = cfg;
    const int idx = m_langCombo->findData(cfg.targetLang);
    if (idx >= 0) {
        QSignalBlocker blocker(m_langCombo);
        m_langCombo->setCurrentIndex(idx);
    }
}

void TranslatePopup::setSwitchableSourceImage(const QImage& image, double dpr) {
    m_switchSourceImage = image;
    m_switchSourceDpr = (dpr > 0.0) ? dpr : 1.0;
    const bool hasImg = !m_switchSourceImage.isNull();
    if (m_overlayBtn) m_overlayBtn->setVisible(hasImg);
    if (m_compareBtn) m_compareBtn->setVisible(hasImg);
}

void TranslatePopup::positionNear(const QPoint& anchorGlobal) {
    const QPoint pt = anchorGlobal.isNull() ? QCursor::pos() : anchorGlobal;
    const QScreen* scr = QGuiApplication::screenAt(pt);
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    int x = pt.x() + 14;
    int y = pt.y() + 14;
    if (x + width() > avail.right() - 8) x = avail.right() - width() - 12;
    if (y + height() > avail.bottom() - 8) y = avail.bottom() - height() - 12;
    x = std::max(avail.left() + 8, x);
    y = std::max(avail.top() + 8, y);
    move(x, y);
}

void TranslatePopup::showPendingOcr(const QPoint& anchorGlobal) {
    m_sourceEdit->clear();
    m_resultEdit->clear();
    m_statusLabel->setStyleSheet(QStringLiteral("color: #4CC2FF; font-size: 12px;"));
    m_statusLabel->setText(QStringLiteral("正在离线识别图中文字..."));
    positionNear(anchorGlobal);
    show();
    raise();
    activateWindow();
}

void TranslatePopup::setOcrError(const QString& errorText) {
    m_statusLabel->setStyleSheet(QStringLiteral("color: #F87171; font-size: 12px;"));
    m_statusLabel->setText(errorText);
}

void TranslatePopup::showAndTranslate(
    const QString& sourceText,
    const TranslateConfig& cfg,
    const QPoint& anchorGlobal) {
    updateConfig(cfg);
    m_sourceEdit->setPlainText(sourceText);
    m_resultEdit->clear();
    if (!isVisible()) {
        positionNear(anchorGlobal);
    }
    show();
    raise();
    activateWindow();
    triggerTranslate();
}

void TranslatePopup::triggerTranslate() {
    if (!m_service) return;
    const QString text = m_sourceEdit->toPlainText().trimmed();
    if (text.isEmpty()) {
        m_statusLabel->setStyleSheet(QStringLiteral("color: #F87171; font-size: 12px;"));
        m_statusLabel->setText(QStringLiteral("请输入或识别需要翻译的文本"));
        return;
    }

    m_statusLabel->setStyleSheet(QStringLiteral("color: #4CC2FF; font-size: 12px;"));
    m_statusLabel->setText(QStringLiteral("正在调用 %1 接口翻译...").arg(m_config.provider));
    m_activeReqId = m_service->translateAsync(m_config, text, m_langCombo->currentData().toString());
}
