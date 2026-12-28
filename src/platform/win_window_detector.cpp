#include "platform/win_window_detector.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <ole2.h>
#include <objbase.h>
#include <UIAutomation.h>
#include <dwmapi.h>

#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QScreen>
#include <shellapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

namespace {

constexpr int kMinValidSize = 4;
constexpr int kMaxUiaDepth = 24;
constexpr int kMaxRawDepth = 10;
constexpr int kMaxUiaNodes = 1200;
constexpr int kMaxUiaBudgetMs = 85;
constexpr int kMaxSiblingCachePerLevel = 48;

template <typename T>
struct ComRel {
    T* ptr = nullptr;
    ComRel() = default;
    explicit ComRel(T* p) : ptr(p) {}
    ComRel(const ComRel&) = delete;
    ComRel& operator=(const ComRel&) = delete;
    ComRel(ComRel&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
    ComRel& operator=(ComRel&& other) noexcept {
        if (this != &other) {
            reset();
            ptr = other.ptr;
            other.ptr = nullptr;
        }
        return *this;
    }
    ~ComRel() { reset(); }
    void reset(T* p = nullptr) {
        if (ptr) ptr->Release();
        ptr = p;
    }
    T** put() {
        reset();
        return &ptr;
    }
    T* operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

QRect toQRect(const RECT& r) {
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

bool sameRectNear(const QRect& a, const QRect& b) {
    return std::abs(a.left() - b.left()) <= 1 &&
           std::abs(a.top() - b.top()) <= 1 &&
           std::abs(a.right() - b.right()) <= 1 &&
           std::abs(a.bottom() - b.bottom()) <= 1;
}

void appendUniqueRect(std::vector<QRect>& dst, const QRect& r, int maxCount = kMaxUiaNodes) {
    if (static_cast<int>(dst.size()) >= maxCount) return;
    if (r.width() < kMinValidSize || r.height() < kMinValidSize) return;
    for (const QRect& ex : dst) {
        if (ex == r) return;
    }
    dst.push_back(r);
}

QRect getWindowBounds(HWND hwnd) {
    RECT rc{};
    if (SUCCEEDED(::DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        QRect r = toQRect(rc);
        if (r.width() >= kMinValidSize && r.height() >= kMinValidSize) {
            return r;
        }
    }
    if (::GetWindowRect(hwnd, &rc)) {
        return toQRect(rc);
    }
    return {};
}

bool isCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    if (SUCCEEDED(::DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

bool isIgnoredHelperWindow(HWND hwnd) {
    const LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED)) {
        return true;
    }
    wchar_t cls[128]{};
    if (::GetClassNameW(hwnd, cls, 128) > 0) {
        if (wcscmp(cls, L"EdgeUiInputTopWndClass") == 0 ||
            wcscmp(cls, L"DummyDWMListenerWindow") == 0 ||
            wcscmp(cls, L"ForegroundStaging") == 0 ||
            wcscmp(cls, L"MSCTFIME UI") == 0 ||
            wcscmp(cls, L"IME") == 0) {
            return true;
        }
    }
    return false;
}

struct ChildEnumCtx {
    std::vector<DetectedRect>* out = nullptr;
    QRect parentRect;
    int zOrder = 0;
    int count = 0;
};

BOOL CALLBACK childEnumProc(HWND child, LPARAM lParam) {
    auto* ctx = reinterpret_cast<ChildEnumCtx*>(lParam);
    if (ctx->count >= 1000) return FALSE;
    if (!::IsWindowVisible(child)) return TRUE;

    RECT rc{};
    if (!::GetWindowRect(child, &rc)) return TRUE;
    QRect cr = toQRect(rc).intersected(ctx->parentRect);
    if (cr.width() < kMinValidSize || cr.height() < kMinValidSize) return TRUE;

    DetectedRect dr;
    dr.physicalRect = cr;
    dr.hwnd = reinterpret_cast<uintptr_t>(child);
    dr.zOrder = ctx->zOrder;
    dr.isSubElement = true;
    ctx->out->push_back(dr);
    ++ctx->count;
    return TRUE;
}

struct TopEnumCtx {
    std::vector<DetectedRect>* out = nullptr;
    uint32_t excludePid = 0;
    int zCounter = 0;
};

QString readWindowTitleWin(HWND hwnd) {
    if (!hwnd || !::IsWindow(hwnd)) return {};
    wchar_t buf[256]{};
    const int len = ::GetWindowTextW(hwnd, buf, 255);
    if (len > 0) {
        return QString::fromWCharArray(buf, len).trimmed();
    }
    return {};
}

BOOL CALLBACK topEnumProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<TopEnumCtx*>(lParam);
    if (!::IsWindowVisible(hwnd) || ::IsIconic(hwnd)) return TRUE;

    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->excludePid) return TRUE;

    if (isCloaked(hwnd) || isIgnoredHelperWindow(hwnd)) return TRUE;

    const QRect bounds = getWindowBounds(hwnd);
    if (bounds.width() < kMinValidSize || bounds.height() < kMinValidSize) return TRUE;

    const int z = ctx->zCounter++;
    DetectedRect top;
    top.physicalRect = bounds;
    top.hwnd = reinterpret_cast<uintptr_t>(hwnd);
    top.zOrder = z;
    top.isSubElement = false;
    top.title = readWindowTitleWin(hwnd);
    ctx->out->push_back(top);

    ChildEnumCtx cctx{ctx->out, bounds, z, 0};
    ::EnumChildWindows(hwnd, childEnumProc, reinterpret_cast<LPARAM>(&cctx));
    return TRUE;
}

QPixmap extractWindowAppIconWin(HWND hwnd, const QString& exePath) {
    HICON hIcon = nullptr;
    DWORD_PTR res = 0;
    if (::SendMessageTimeoutW(hwnd, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 50, &res) && res) {
        hIcon = reinterpret_cast<HICON>(res);
    }
    if (!hIcon) {
        hIcon = reinterpret_cast<HICON>(::GetClassLongPtrW(hwnd, GCLP_HICON));
    }
    if (!hIcon) {
        hIcon = reinterpret_cast<HICON>(::GetClassLongPtrW(hwnd, GCLP_HICONSM));
    }
    HICON ownedIcon = nullptr;
    if (!hIcon && !exePath.isEmpty()) {
        const std::wstring wPath = exePath.toStdWString();
        HICON largeIcon = nullptr;
        if (::ExtractIconExW(wPath.c_str(), 0, &largeIcon, nullptr, 1) > 0 && largeIcon) {
            hIcon = largeIcon;
            ownedIcon = largeIcon;
        }
    }
    QPixmap pm;
    if (hIcon) {
        QImage img = QImage::fromHICON(hIcon);
        if (!img.isNull()) {
            pm = QPixmap::fromImage(img.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            pm.setDevicePixelRatio(2.0);
        }
    }
    if (ownedIcon) {
        ::DestroyIcon(ownedIcon);
    }
    return pm;
}

QString readProcessExePathWin(DWORD pid) {
    if (pid == 0) return {};
    HANDLE hProc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t buf[MAX_PATH]{};
    DWORD len = MAX_PATH;
    QString out;
    if (::QueryFullProcessImageNameW(hProc, 0, buf, &len) && len > 0) {
        out = QString::fromWCharArray(buf, static_cast<int>(len));
    }
    ::CloseHandle(hProc);
    return out;
}

struct AppListEnumCtx {
    std::vector<AppWindowInfo>* out = nullptr;
    uint32_t excludePid = 0;
};

BOOL CALLBACK appListEnumProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<AppListEnumCtx*>(lParam);
    if (!::IsWindowVisible(hwnd)) return TRUE;

    const LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return TRUE;
    if (isIgnoredHelperWindow(hwnd)) return TRUE;

    const bool minimized = (::IsIconic(hwnd) != FALSE);
    if (!minimized && isCloaked(hwnd)) return TRUE;

    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == ctx->excludePid) return TRUE;

    QRect phys;
    if (minimized) {
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        if (::GetWindowPlacement(hwnd, &wp)) {
            phys = toQRect(wp.rcNormalPosition);
        }
    } else {
        phys = getWindowBounds(hwnd);
    }
    if (phys.width() < 100 || phys.height() < 80) return TRUE;

    const QString title = readWindowTitleWin(hwnd);
    const QString exePath = readProcessExePathWin(pid);
    const QString appName = exePath.isEmpty() ? QString() : QFileInfo(exePath).completeBaseName();
    if (title.isEmpty() && appName.isEmpty()) return TRUE;

    AppWindowInfo wi;
    wi.windowId = reinterpret_cast<uintptr_t>(hwnd);
    wi.pid = static_cast<uint32_t>(pid);
    wi.appName = appName.isEmpty() ? title : appName;
    wi.windowTitle = title;
    wi.physicalRect = phys;
    wi.minimized = minimized;
    wi.dpr = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->devicePixelRatio() : 1.0;
    QRect logRect;
    if (!minimized && queryWindowBounds(wi.windowId, nullptr, &logRect, nullptr)) {
        wi.logicalRect = logRect;
    } else {
        const double d = wi.dpr > 0.0 ? wi.dpr : 1.0;
        wi.logicalRect = QRect(qRound(phys.x() / d), qRound(phys.y() / d),
                               std::max(1, qRound(phys.width() / d)), std::max(1, qRound(phys.height() / d)));
    }
    wi.appIcon = extractWindowAppIconWin(hwnd, exePath);
    ctx->out->push_back(std::move(wi));
    return TRUE;
}

}  // namespace

std::vector<DetectedRect> snapshotVisibleWindows(uint32_t excludePid) {
    std::vector<DetectedRect> out;
    out.reserve(512);
    TopEnumCtx ctx{&out, excludePid, 0};
    ::EnumWindows(topEnumProc, reinterpret_cast<LPARAM>(&ctx));
    return out;
}

std::vector<AppWindowInfo> listRecordableAppWindows(uint32_t excludePid) {
    std::vector<AppWindowInfo> out;
    out.reserve(64);
    AppListEnumCtx ctx{&out, excludePid};
    ::EnumWindows(appListEnumProc, reinterpret_cast<LPARAM>(&ctx));

    std::vector<AppWindowInfo> active;
    std::vector<AppWindowInfo> minimized;
    for (AppWindowInfo& wi : out) {
        if (!wi.minimized) active.push_back(std::move(wi));
        else minimized.push_back(std::move(wi));
    }
    std::sort(minimized.begin(), minimized.end(), [](const AppWindowInfo& a, const AppWindowInfo& b) {
        const int cmp = QString::compare(a.appName, b.appName, Qt::CaseInsensitive);
        if (cmp != 0) return cmp < 0;
        return QString::compare(a.windowTitle, b.windowTitle, Qt::CaseInsensitive) < 0;
    });
    active.insert(active.end(),
                  std::make_move_iterator(minimized.begin()),
                  std::make_move_iterator(minimized.end()));
    return active;
}

bool activateAppWindow(uintptr_t windowId, uint32_t) {
    HWND hwnd = reinterpret_cast<HWND>(windowId);
    if (!hwnd || !::IsWindow(hwnd)) return false;
    if (::IsIconic(hwnd)) {
        ::ShowWindow(hwnd, SW_RESTORE);
    }
    ::BringWindowToTop(hwnd);
    if (!::SetForegroundWindow(hwnd)) {
        const HWND fg = ::GetForegroundWindow();
        const DWORD fgThread = fg ? ::GetWindowThreadProcessId(fg, nullptr) : 0;
        const DWORD curThread = ::GetCurrentThreadId();
        if (fgThread && fgThread != curThread) {
            ::AttachThreadInput(curThread, fgThread, TRUE);
            ::SetForegroundWindow(hwnd);
            ::BringWindowToTop(hwnd);
            ::AttachThreadInput(curThread, fgThread, FALSE);
        }
    }
    return true;
}

bool queryWindowBounds(
    uintptr_t hwndVal,
    QRect* physRectOut,
    QRect* logicalRectOut,
    bool* minimizedOut) {
    HWND hwnd = reinterpret_cast<HWND>(hwndVal);
    if (!hwnd || !::IsWindow(hwnd) || !::IsWindowVisible(hwnd)) {
        return false;
    }
    if (minimizedOut) {
        *minimizedOut = (::IsIconic(hwnd) != FALSE);
    }
    if (::IsIconic(hwnd)) {
        return true;
    }
    const QRect phys = getWindowBounds(hwnd);
    if (phys.width() < kMinValidSize || phys.height() < kMinValidSize) {
        return false;
    }
    if (physRectOut) *physRectOut = phys;
    if (logicalRectOut) {
        HMONITOR hMon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        const QScreen* matched = nullptr;
        QRect monPhys;
        if (hMon && ::GetMonitorInfoW(hMon, &mi)) {
            monPhys = toQRect(mi.rcMonitor);
            const QString dev = QString::fromWCharArray(mi.szDevice);
            for (const QScreen* s : QGuiApplication::screens()) {
                if (s && s->name().compare(dev, Qt::CaseInsensitive) == 0) {
                    matched = s;
                    break;
                }
            }
        }
        if (matched && monPhys.width() > 0 && monPhys.height() > 0) {
            const QRect mg = matched->geometry();
            const double sx = static_cast<double>(monPhys.width()) / mg.width();
            const double sy = static_cast<double>(monPhys.height()) / mg.height();
            *logicalRectOut = QRect(
                mg.x() + qRound((phys.x() - monPhys.x()) / sx),
                mg.y() + qRound((phys.y() - monPhys.y()) / sy),
                std::max(1, qRound(phys.width() / sx)),
                std::max(1, qRound(phys.height() / sy)));
        } else {
            const qreal dpr = QGuiApplication::primaryScreen()
                ? QGuiApplication::primaryScreen()->devicePixelRatio()
                : 1.0;
            *logicalRectOut = QRect(
                qRound(phys.x() / dpr),
                qRound(phys.y() / dpr),
                std::max(1, qRound(phys.width() / dpr)),
                std::max(1, qRound(phys.height() / dpr)));
        }
    }
    return true;
}

QString queryWindowTitle(uintptr_t hwndVal) {
    return readWindowTitleWin(reinterpret_cast<HWND>(hwndVal));
}

struct UiaElementCache::Impl {
    struct Probe {
        uintptr_t hwnd = 0;
        QPoint pt;
        bool hasPoint = false;
        uint64_t generation = 0;
        std::function<void()> onReady;
    };

    mutable std::mutex mutex;
    std::condition_variable cv;
    Probe pendingProbe;
    bool hasPendingProbe = false;
    std::unordered_map<uintptr_t, std::vector<QRect>> cache;
    std::unordered_map<uintptr_t, QPoint> lastProbedPt;
    uint64_t generation = 1;
    bool stop = false;
    std::thread worker;

    Impl() {
        worker = std::thread([this]() { workerLoop(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop = true;
            ++generation;
            hasPendingProbe = false;
        }
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
    }

    static bool readCachedRect(IUIAutomationElement* elem, const QRect& rootBounds, QRect* outRect, BOOL* outOffscreen) {
        BOOL offscreen = FALSE;
        elem->get_CachedIsOffscreen(&offscreen);
        if (outOffscreen) *outOffscreen = offscreen;

        RECT rc{};
        if (FAILED(elem->get_CachedBoundingRectangle(&rc))) {
            if (outRect) *outRect = {};
            return false;
        }
        QRect r = toQRect(rc);
        if (!rootBounds.isEmpty() && r.width() > 0 && r.height() > 0) {
            r = r.intersected(rootBounds);
        }
        if (outRect) *outRect = r;
        return !offscreen && r.width() >= kMinValidSize && r.height() >= kMinValidSize;
    }

    static void spatialDescent(
        IUIAutomationElement* startElem,
        IUIAutomationCondition* trueCond,
        IUIAutomationCacheRequest* cacheReq,
        const QRect& rootBounds,
        const QPoint& targetPt,
        bool hasTargetPt,
        int maxDepth,
        std::chrono::steady_clock::time_point startTime,
        std::vector<QRect>& rectsOut,
        IUIAutomationElement** deepestHitOut,
        qint64* smallestHitAreaOut) {
        if (!startElem || !trueCond || !cacheReq) return;

        struct StackNode {
            IUIAutomationElement* elem = nullptr;
            int depth = 0;
        };
        std::deque<StackNode> stack;
        startElem->AddRef();
        stack.push_back({startElem, 0});

        while (!stack.empty() && static_cast<int>(rectsOut.size()) < kMaxUiaNodes) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startTime).count();
            if (elapsed >= kMaxUiaBudgetMs) break;

            StackNode cur = stack.front();
            stack.pop_front();

            if (cur.depth >= maxDepth) {
                cur.elem->Release();
                continue;
            }

            IUIAutomationElementArray* rawArr = nullptr;
            const HRESULT hrArr = cur.elem->FindAllBuildCache(TreeScope_Children, trueCond, cacheReq, &rawArr);
            ComRel<IUIAutomationElementArray> arr(rawArr);
            if (FAILED(hrArr) || !arr) {
                cur.elem->Release();
                continue;
            }

            int len = 0;
            arr->get_Length(&len);
            const int cappedLen = std::min(len, 400);

            struct ChildCandidate {
                IUIAutomationElement* elem = nullptr;
                qint64 area = std::numeric_limits<qint64>::max();
            };
            std::vector<ChildCandidate> spatialHits;
            std::vector<IUIAutomationElement*> emptyRectFallbacks;

            int sibCached = 0;
            for (int i = 0; i < cappedLen; ++i) {
                IUIAutomationElement* rawChild = nullptr;
                if (FAILED(arr->GetElement(i, &rawChild)) || !rawChild) continue;

                QRect cr;
                BOOL offscreen = FALSE;
                const bool valid = readCachedRect(rawChild, rootBounds, &cr, &offscreen);
                if (valid) {
                    const qint64 area = static_cast<qint64>(cr.width()) * cr.height();
                    const bool containsPt = hasTargetPt && cr.adjusted(-2, -2, 2, 2).contains(targetPt);
                    if (containsPt) {
                        appendUniqueRect(rectsOut, cr);
                        if (deepestHitOut && smallestHitAreaOut && area < *smallestHitAreaOut) {
                            *smallestHitAreaOut = area;
                            if (*deepestHitOut) (*deepestHitOut)->Release();
                            rawChild->AddRef();
                            *deepestHitOut = rawChild;
                        }
                        rawChild->AddRef();
                        spatialHits.push_back({rawChild, area});
                    } else if (cur.depth >= 1 && sibCached < kMaxSiblingCachePerLevel) {
                        appendUniqueRect(rectsOut, cr);
                        ++sibCached;
                    } else if (!hasTargetPt && i < 24) {
                        appendUniqueRect(rectsOut, cr);
                        rawChild->AddRef();
                        spatialHits.push_back({rawChild, area});
                    }
                } else if (!offscreen && (cr.width() <= 0 || cr.height() <= 0) &&
                           emptyRectFallbacks.size() < 4) {
                    rawChild->AddRef();
                    emptyRectFallbacks.push_back(rawChild);
                }
                rawChild->Release();
            }

            std::sort(spatialHits.begin(), spatialHits.end(),
                      [](const ChildCandidate& a, const ChildCandidate& b) { return a.area < b.area; });

            const int maxBranches = hasTargetPt ? 3 : 24;
            int pushed = 0;
            for (size_t i = 0; i < spatialHits.size(); ++i) {
                if (pushed < maxBranches) {
                    stack.push_front({spatialHits[i].elem, cur.depth + 1});
                    ++pushed;
                } else {
                    spatialHits[i].elem->Release();
                }
            }
            for (IUIAutomationElement* fb : emptyRectFallbacks) {
                if (pushed < maxBranches + 2 && cur.depth < 8) {
                    stack.push_back({fb, cur.depth + 1});
                    ++pushed;
                } else {
                    fb->Release();
                }
            }

            cur.elem->Release();
        }

        while (!stack.empty()) {
            stack.front().elem->Release();
            stack.pop_front();
        }
    }

    static std::vector<QRect> collectUiaRectsAtPoint(
        IUIAutomation* uia,
        IUIAutomationCacheRequest* controlReq,
        IUIAutomationCacheRequest* rawReq,
        IUIAutomationCondition* trueCond,
        HWND hwnd,
        const QPoint& targetPt,
        bool hasTargetPt) {
        std::vector<QRect> rects;
        if (!uia || !controlReq || !trueCond || !::IsWindow(hwnd)) return rects;

        IUIAutomationElement* rawRoot = nullptr;
        if (FAILED(uia->ElementFromHandleBuildCache(hwnd, controlReq, &rawRoot)) || !rawRoot) {
            return rects;
        }
        ComRel<IUIAutomationElement> root(rawRoot);

        const QRect rootBounds = getWindowBounds(hwnd);
        const auto startTime = std::chrono::steady_clock::now();

        QRect rootRect;
        if (readCachedRect(root.ptr, rootBounds, &rootRect, nullptr)) {
            appendUniqueRect(rects, rootRect);
        }

        IUIAutomationElement* deepestHit = nullptr;
        qint64 smallestArea = rootRect.isEmpty()
            ? std::numeric_limits<qint64>::max()
            : static_cast<qint64>(rootRect.width()) * rootRect.height();

        spatialDescent(
            root.ptr, trueCond, controlReq, rootBounds, targetPt, hasTargetPt,
            kMaxUiaDepth, startTime, rects, &deepestHit, &smallestArea);

        // If ControlView only found a coarse container (> 48x48), drill deeper using RawView
        // so non-control Chromium/Electron/Qt/WinUI icons, spans, and images are discovered.
        const bool needRawDrill = hasTargetPt && rawReq &&
            (smallestArea > 48LL * 48LL || deepestHit == nullptr);
        if (needRawDrill) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startTime).count();
            if (elapsed < kMaxUiaBudgetMs) {
                IUIAutomationElement* rawStart = deepestHit ? deepestHit : root.ptr;
                qint64 dummyArea = smallestArea;
                spatialDescent(
                    rawStart, trueCond, rawReq, rootBounds, targetPt, hasTargetPt,
                    kMaxRawDepth, startTime, rects, nullptr, &dummyArea);
            }
        }
        if (deepestHit) deepestHit->Release();
        return rects;
    }

    void workerLoop() {
        const HRESULT hrCom = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool needUninit = (hrCom == S_OK || hrCom == S_FALSE);

        ComRel<IUIAutomation> uia;
        if (FAILED(::CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_IUIAutomation, reinterpret_cast<void**>(uia.put())))) {
            ::CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                               IID_IUIAutomation, reinterpret_cast<void**>(uia.put()));
        }

        ComRel<IUIAutomationCondition> trueCond;
        ComRel<IUIAutomationCondition> controlCond;
        ComRel<IUIAutomationCondition> rawCond;
        ComRel<IUIAutomationCacheRequest> controlReq;
        ComRel<IUIAutomationCacheRequest> rawReq;

        if (uia) {
            uia->CreateTrueCondition(trueCond.put());
            uia->get_ControlViewCondition(controlCond.put());
            uia->get_RawViewCondition(rawCond.put());

            auto makeReq = [&](IUIAutomationCondition* filterCond, ComRel<IUIAutomationCacheRequest>& outReq) {
                if (SUCCEEDED(uia->CreateCacheRequest(outReq.put())) && outReq) {
                    outReq->AddProperty(UIA_BoundingRectanglePropertyId);
                    outReq->AddProperty(UIA_IsOffscreenPropertyId);
                    outReq->put_TreeScope(TreeScope_Element);
                    if (filterCond) {
                        outReq->put_TreeFilter(filterCond);
                    }
                }
            };
            makeReq(controlCond.ptr, controlReq);
            makeReq(rawCond.ptr, rawReq);
        }

        while (true) {
            Probe job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return stop || hasPendingProbe; });
                if (stop) break;
                job = std::move(pendingProbe);
                hasPendingProbe = false;
                if (job.generation != generation) {
                    continue;
                }
            }

            std::vector<QRect> rects;
            if (uia && controlReq && trueCond) {
                rects = collectUiaRectsAtPoint(
                    uia.ptr, controlReq.ptr, rawReq.ptr, trueCond.ptr,
                    reinterpret_cast<HWND>(job.hwnd), job.pt, job.hasPoint);
            }

            std::function<void()> cb;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (job.generation == generation) {
                    std::vector<QRect>& dst = cache[job.hwnd];
                    for (const QRect& r : rects) {
                        appendUniqueRect(dst, r, 1500);
                    }
                    cb = std::move(job.onReady);
                }
            }
            if (cb) {
                cb();
            }
        }

        rawReq.reset();
        controlReq.reset();
        rawCond.reset();
        controlCond.reset();
        trueCond.reset();
        uia.reset();
        if (needUninit) ::CoUninitialize();
    }
};

UiaElementCache::UiaElementCache() : m_impl(std::make_unique<Impl>()) {}
UiaElementCache::~UiaElementCache() = default;

void UiaElementCache::reset() {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    ++m_impl->generation;
    m_impl->hasPendingProbe = false;
    m_impl->cache.clear();
    m_impl->lastProbedPt.clear();
}

void UiaElementCache::requestForWindow(uintptr_t hwnd, std::function<void()> onReady) {
    if (hwnd == 0) return;
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (m_impl->cache.contains(hwnd)) return;
        m_impl->pendingProbe = {hwnd, QPoint(), false, m_impl->generation, std::move(onReady)};
        m_impl->hasPendingProbe = true;
    }
    m_impl->cv.notify_one();
}

void UiaElementCache::requestAtPoint(uintptr_t hwnd, const QPoint& globalPhysPt, std::function<void()> onReady) {
    if (hwnd == 0) return;
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        auto it = m_impl->lastProbedPt.find(hwnd);
        if (it != m_impl->lastProbedPt.end() &&
            (it->second - globalPhysPt).manhattanLength() < 4 &&
            m_impl->cache.contains(hwnd)) {
            return;
        }
        m_impl->lastProbedPt[hwnd] = globalPhysPt;
        m_impl->pendingProbe = {hwnd, globalPhysPt, true, m_impl->generation, std::move(onReady)};
        m_impl->hasPendingProbe = true;
    }
    m_impl->cv.notify_one();
}

std::vector<QRect> UiaElementCache::elementsForWindow(uintptr_t hwnd) const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    auto it = m_impl->cache.find(hwnd);
    if (it != m_impl->cache.end()) {
        return it->second;
    }
    return {};
}
