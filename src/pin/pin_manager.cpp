#include "pin/pin_manager.h"

#include "capture/color_utils.h"
#include "pin/card_renderer.h"
#include "pin/pin_window.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QScreen>
#include <QUrl>
#include <algorithm>

PinManager::PinManager(OcrService* ocrService, QObject* parent)
    : QObject(parent), m_ocrService(ocrService) {}

PinManager::~PinManager() {
    closeAll();
}

void PinManager::pruneDead() {
    m_pins.erase(
        std::remove_if(m_pins.begin(), m_pins.end(), [](const QPointer<PinWindow>& p) { return p.isNull(); }),
        m_pins.end());
}

void PinManager::updateSettings(
    const QString& saveDir,
    const QString& saveFormat,
    int jpegQuality,
    const QString& doubleClickAction,
    const QString& ocrLang) {
    m_saveDir = saveDir;
    m_saveFormat = saveFormat.isEmpty() ? QStringLiteral("png") : saveFormat.toLower();
    m_jpegQuality = jpegQuality;
    m_doubleClickAction = doubleClickAction.isEmpty() ? QStringLiteral("close") : doubleClickAction;
    m_ocrLang = ocrLang.isEmpty() ? QStringLiteral("auto") : ocrLang;

    pruneDead();
    for (const auto& p : m_pins) {
        if (p) {
            p->setDoubleClickAction(m_doubleClickAction);
            p->setOcrLanguage(m_ocrLang);
        }
    }
}

QPoint PinManager::nextCascadePosition(const QSize& winSize) {
    const QScreen* scr = QGuiApplication::screenAt(QCursor::pos());
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const int offset = (m_cascadeStep++ % 6) * 28;
    const int x = avail.center().x() - winSize.width() / 2 + offset;
    const int y = avail.center().y() - winSize.height() / 2 + offset;
    return QPoint(
        qBound(avail.left() + 8, x, std::max(avail.left() + 8, avail.right() - winSize.width() - 8)),
        qBound(avail.top() + 8, y, std::max(avail.top() + 8, avail.bottom() - winSize.height() - 8)));
}

PinWindow* PinManager::pinImage(
    const QImage& image,
    const QPoint& globalLogicalPos,
    double sourceDpr,
    const QString& sourceText,
    bool hasExplicitPos) {
    if (image.isNull()) return nullptr;
    pruneDead();

    QImage img = image;
    if (sourceDpr > 0.0 && img.devicePixelRatio() <= 1.01 && sourceDpr != 1.0) {
        img.setDevicePixelRatio(sourceDpr);
    }

    auto* pin = new PinWindow(img, m_ocrService, m_ocrLang, m_doubleClickAction, sourceText);
    connect(pin, &PinWindow::saveRequested, this, &PinManager::handleSavePinImage);
    connect(pin, &PinWindow::translateTextRequested, this, &PinManager::translateTextRequested);
    connect(pin, &PinWindow::translateImageRequested, this, &PinManager::translateImageRequested);
    connect(pin, &PinWindow::translateOverlayRequested, this, &PinManager::translateOverlayRequested);
    connect(pin, &PinWindow::closeRequested, this, [this](PinWindow* closedPin) {
        m_pins.removeAll(QPointer<PinWindow>(closedPin));
    });

    if (hasExplicitPos || !globalLogicalPos.isNull()) {
        pin->move(globalLogicalPos);
    } else {
        pin->move(nextCascadePosition(pin->size()));
    }

    m_pins.push_back(pin);
    m_allHidden = false;
    pin->show();
    pin->raise();
    return pin;
}

PinWindow* PinManager::pinFromClipboard(const QImage& fallbackLastCapture) {
    const QClipboard* cb = QApplication::clipboard();
    const QMimeData* mime = cb ? cb->mimeData() : nullptr;

    if (mime) {
        if (mime->hasImage()) {
            const QImage img = cb->image();
            if (!img.isNull()) {
                return pinImage(img, QPoint(), img.devicePixelRatio());
            }
        }
        if (mime->hasUrls()) {
            for (const QUrl& url : mime->urls()) {
                if (url.isLocalFile()) {
                    const QImage fileImg(url.toLocalFile());
                    if (!fileImg.isNull()) {
                        return pinImage(fileImg, QPoint(), 1.0);
                    }
                }
            }
        }
        if (mime->hasText()) {
            const QString txt = mime->text();
            if (!txt.trimmed().isEmpty()) {
                QColor parsedColor;
                if (color_utils::tryParseColorText(txt, &parsedColor)) {
                    const QImage card = card_renderer::renderColorCard(parsedColor, txt.trimmed());
                    return pinImage(card, QPoint(), card.devicePixelRatio(), txt.trimmed());
                }
                const QImage card = card_renderer::renderTextCard(txt);
                return pinImage(card, QPoint(), card.devicePixelRatio(), txt);
            }
        }
    }

    if (!fallbackLastCapture.isNull()) {
        return pinImage(fallbackLastCapture, QPoint(), fallbackLastCapture.devicePixelRatio());
    }
    return nullptr;
}

void PinManager::toggleAllVisible() {
    pruneDead();
    if (m_pins.isEmpty()) return;

    bool anyVisible = false;
    for (const auto& p : m_pins) {
        if (p && p->isVisible()) {
            anyVisible = true;
            break;
        }
    }

    m_allHidden = anyVisible;
    for (const auto& p : m_pins) {
        if (p) {
            p->setVisible(!m_allHidden);
            if (!m_allHidden) p->raise();
        }
    }
}

void PinManager::disableAllClickThrough() {
    pruneDead();
    for (const auto& p : m_pins) {
        if (p && p->isClickThrough()) {
            p->setClickThrough(false);
        }
    }
}

void PinManager::closeAll() {
    for (const auto& p : m_pins) {
        if (p) {
            p->close();
        }
    }
    m_pins.clear();
}

int PinManager::activePinCount() const {
    int n = 0;
    for (const auto& p : m_pins) {
        if (!p.isNull()) ++n;
    }
    return n;
}

void PinManager::handleSavePinImage(const QImage& img) {
    if (img.isNull()) return;
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString dir = m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir;
    QDir().mkpath(dir);
    const QString defaultPath = QDir(dir).filePath(QStringLiteral("WhitePin_Pin_%1.%2").arg(ts, m_saveFormat));

    const QString chosen = QFileDialog::getSaveFileName(
        nullptr,
        QStringLiteral("保存贴图"),
        defaultPath,
        QStringLiteral("PNG 图片 (*.png);;JPEG 图片 (*.jpg *.jpeg);;BMP 位图 (*.bmp)"));
    if (chosen.isEmpty()) return;
    card_renderer::saveImageFile(img, chosen, m_jpegQuality);
}
