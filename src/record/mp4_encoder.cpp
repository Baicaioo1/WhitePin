#include "record/mp4_encoder.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <objbase.h>
#include <wrl/client.h>

#include <QFile>
#include <QPainter>
#include <algorithm>
#include <cstdint>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {

QString formatHr(const char* stage, HRESULT hr) {
    return QStringLiteral("%1 (HRESULT=0x%2)")
        .arg(QString::fromUtf8(stage))
        .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
}

bool patchMp4ToQuickTimeMov(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadWrite)) {
        return false;
    }
    if (f.size() < 24) {
        return false;
    }
    QByteArray header = f.read(24);
    if (header.size() < 24) return false;
    const quint32 boxSize = (static_cast<quint32>(static_cast<uchar>(header[0])) << 24) |
                            (static_cast<quint32>(static_cast<uchar>(header[1])) << 16) |
                            (static_cast<quint32>(static_cast<uchar>(header[2])) << 8) |
                            static_cast<quint32>(static_cast<uchar>(header[3]));
    if (boxSize < 20 || header.mid(4, 4) != QByteArrayLiteral("ftyp")) {
        return false;
    }
    // Rewrite major_brand ("qt  "), minor_version (0x00000200), and first compatible brand ("qt  ")
    // while keeping total ftyp size unchanged so all moov/stco/co64 offsets stay valid.
    header[8] = 'q'; header[9] = 't'; header[10] = ' '; header[11] = ' ';
    header[12] = 0x00; header[13] = 0x00; header[14] = 0x02; header[15] = 0x00;
    header[16] = 'q'; header[17] = 't'; header[18] = ' '; header[19] = ' ';
    f.seek(0);
    const bool ok = (f.write(header.constData(), 20) == 20);
    f.flush();
    f.close();
    return ok;
}

}  // namespace

struct Mp4Encoder::Impl {
    int width = 0;
    int height = 0;
    int fps = 30;
    bool isMov = false;
    bool usingTempMp4 = false;
    QString finalPath;
    QString writePath;
    bool comNeedUninit = false;
    bool mfStarted = false;
    bool opened = false;
    bool finished = false;
    DWORD streamIndex = 0;
    ComPtr<IMFSinkWriter> writer;

    ~Impl() {
        cleanup();
    }

    void cleanup() {
        writer.Reset();
        if (mfStarted) {
            ::MFShutdown();
            mfStarted = false;
        }
        if (comNeedUninit) {
            ::CoUninitialize();
            comNeedUninit = false;
        }
    }
};

Mp4Encoder::Mp4Encoder() : m_impl(std::make_unique<Impl>()) {}
Mp4Encoder::~Mp4Encoder() {
    if (m_impl && m_impl->opened && !m_impl->finished) {
        finish();
    }
}

QSize Mp4Encoder::encodedSize() const {
    return QSize(m_impl->width, m_impl->height);
}

bool Mp4Encoder::open(const QString& filePath, int width, int height, int fps, QString* errorOut) {
    if (width < 16 || height < 16) {
        if (errorOut) *errorOut = QStringLiteral("录屏区域过小（至少 16×16 像素）");
        return false;
    }

    m_impl->width = std::max(16, width & ~1);
    m_impl->height = std::max(16, height & ~1);
    m_impl->fps = std::clamp(fps, 1, 120);
    m_impl->isMov = filePath.endsWith(QLatin1String(".mov"), Qt::CaseInsensitive);
    m_impl->usingTempMp4 = false;
    m_impl->finalPath = filePath;
    m_impl->writePath = filePath;
    m_impl->opened = false;
    m_impl->finished = false;

    const HRESULT hrCom = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    m_impl->comNeedUninit = (hrCom == S_OK || hrCom == S_FALSE);

    HRESULT hr = ::MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) {
        if (errorOut) *errorOut = formatHr("MFStartup 失败", hr);
        m_impl->cleanup();
        return false;
    }
    m_impl->mfStarted = true;

    ComPtr<IMFAttributes> attrs;
    hr = ::MFCreateAttributes(&attrs, 3);
    if (SUCCEEDED(hr) && attrs) {
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    }

    QFile::remove(filePath);
    hr = ::MFCreateSinkWriterFromURL(m_impl->writePath.toStdWString().c_str(), nullptr, attrs.Get(), &m_impl->writer);
    if (FAILED(hr) && m_impl->isMov) {
        m_impl->writePath = filePath + QStringLiteral(".tmp.mp4");
        m_impl->usingTempMp4 = true;
        QFile::remove(m_impl->writePath);
        hr = ::MFCreateSinkWriterFromURL(m_impl->writePath.toStdWString().c_str(), nullptr, attrs.Get(), &m_impl->writer);
    }
    if (FAILED(hr)) {
        if (errorOut) *errorOut = formatHr("创建视频 SinkWriter 失败", hr);
        m_impl->cleanup();
        return false;
    }

    const uint64_t calcBitrate =
        (static_cast<uint64_t>(m_impl->width) * static_cast<uint64_t>(m_impl->height) *
         static_cast<uint64_t>(m_impl->fps) * 14ULL) / 100ULL;
    const UINT32 bitrate = static_cast<UINT32>(std::clamp<uint64_t>(calcBitrate, 2500000ULL, 60000000ULL));

    ComPtr<IMFMediaType> outType;
    hr = ::MFCreateMediaType(&outType);
    if (SUCCEEDED(hr)) {
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        ::MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, m_impl->width, m_impl->height);
        ::MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, m_impl->fps, 1);
        ::MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = m_impl->writer->AddStream(outType.Get(), &m_impl->streamIndex);
        if (FAILED(hr) && m_impl->fps > 60) {
            // Some legacy Windows GPU MFTs cap H.264 stream header rate at 60 FPS; fall back header rate
            // while preserving exact per-frame timestamps so 120 FPS capture still opens cleanly.
            ::MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, 60, 1);
            hr = m_impl->writer->AddStream(outType.Get(), &m_impl->streamIndex);
        }
    }
    if (FAILED(hr)) {
        if (errorOut) *errorOut = formatHr("配置 H.264 输出流失败", hr);
        m_impl->cleanup();
        return false;
    }

    ComPtr<IMFMediaType> inType;
    hr = ::MFCreateMediaType(&inType);
    if (SUCCEEDED(hr)) {
        inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        ::MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, m_impl->width, m_impl->height);
        ::MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, m_impl->fps, 1);
        ::MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = m_impl->writer->SetInputMediaType(m_impl->streamIndex, inType.Get(), nullptr);
    }
    if (FAILED(hr)) {
        if (errorOut) *errorOut = formatHr("配置 RGB32 输入格式失败", hr);
        m_impl->cleanup();
        return false;
    }

    hr = m_impl->writer->BeginWriting();
    if (FAILED(hr)) {
        if (errorOut) *errorOut = formatHr("BeginWriting 失败", hr);
        m_impl->cleanup();
        return false;
    }

    m_impl->opened = true;
    return true;
}

bool Mp4Encoder::writeFrame(const QImage& rawFrame, qint64 timestampMs, qint64 durationMs) {
    if (!m_impl->opened || m_impl->finished || !m_impl->writer || rawFrame.isNull()) {
        return false;
    }

    QImage img = rawFrame;
    img.setDevicePixelRatio(1.0);
    if (img.width() != m_impl->width || img.height() != m_impl->height) {
        QImage canvas(m_impl->width, m_impl->height, QImage::Format_RGB32);
        canvas.fill(Qt::black);
        const QImage scaled = img.scaled(m_impl->width, m_impl->height, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPainter cp(&canvas);
        cp.drawImage((m_impl->width - scaled.width()) / 2, (m_impl->height - scaled.height()) / 2, scaled);
        cp.end();
        img = std::move(canvas);
    } else {
        img = img.convertToFormat(QImage::Format_RGB32);
    }

    const DWORD stride = static_cast<DWORD>(m_impl->width) * 4u;
    const DWORD bufSize = stride * static_cast<DWORD>(m_impl->height);

    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(::MFCreateMemoryBuffer(bufSize, &buf)) || !buf) {
        return false;
    }

    BYTE* dst = nullptr;
    if (FAILED(buf->Lock(&dst, nullptr, nullptr)) || !dst) {
        return false;
    }

    // Media Foundation RGB32 expects bottom-up scanlines
    for (int y = 0; y < m_impl->height; ++y) {
        const uchar* srcRow = img.constScanLine(m_impl->height - 1 - y);
        std::memcpy(dst + static_cast<size_t>(y) * stride, srcRow, stride);
    }
    buf->Unlock();
    buf->SetCurrentLength(bufSize);

    ComPtr<IMFSample> sample;
    if (FAILED(::MFCreateSample(&sample)) || !sample) {
        return false;
    }
    sample->AddBuffer(buf.Get());
    sample->SetSampleTime(timestampMs * 10000LL);
    sample->SetSampleDuration(std::max<qint64>(1, durationMs) * 10000LL);

    return SUCCEEDED(m_impl->writer->WriteSample(m_impl->streamIndex, sample.Get()));
}

bool Mp4Encoder::finish() {
    if (!m_impl->opened || m_impl->finished) return m_impl->finished;
    m_impl->finished = true;

    bool ok = false;
    if (m_impl->writer) {
        ok = SUCCEEDED(m_impl->writer->Finalize());
    }
    m_impl->cleanup();

    if (ok && m_impl->isMov) {
        ok = patchMp4ToQuickTimeMov(m_impl->writePath);
    }
    if (m_impl->usingTempMp4) {
        if (ok) {
            QFile::remove(m_impl->finalPath);
            ok = QFile::rename(m_impl->writePath, m_impl->finalPath);
        } else {
            QFile::remove(m_impl->writePath);
        }
    }
    return ok;
}
