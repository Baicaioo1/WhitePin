#include "platform/win_window_detector.h"
#include "platform/mac_coords.h"

#import <ApplicationServices/ApplicationServices.h>
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

namespace {

constexpr int kMinValidSize = 4;
constexpr int kMaxAxDepth = 10;
constexpr int kMaxAxNodes = 260;
constexpr int kMaxAxBudgetMs = 28;
constexpr int kMaxSiblingsPerLevel = 24;

std::mutex g_topoCacheMu;
mac_coords::DisplayTopology g_cachedTopo;
std::chrono::steady_clock::time_point g_cachedTopoAt{};

mac_coords::DisplayTopology cachedTopology() {
    std::lock_guard<std::mutex> lock(g_topoCacheMu);
    const auto now = std::chrono::steady_clock::now();
    if (!g_cachedTopo.displays.empty() &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - g_cachedTopoAt).count() < 1500) {
        return g_cachedTopo;
    }
    g_cachedTopo = mac_coords::queryTopology();
    g_cachedTopoAt = now;
    return g_cachedTopo;
}

template <typename T>
struct ScopedCf {
    T ptr = nullptr;
    ScopedCf() = default;
    explicit ScopedCf(T p) : ptr(p) {}
    ~ScopedCf() { reset(); }
    ScopedCf(const ScopedCf&) = delete;
    ScopedCf& operator=(const ScopedCf&) = delete;
    void reset(T p = nullptr) {
        if (ptr) CFRelease(ptr);
        ptr = p;
    }
    T retainCopy() const {
        if (ptr) CFRetain(ptr);
        return ptr;
    }
};

struct WinMeta {
    pid_t pid = 0;
    QRect physRect;
};

std::mutex g_winMetaMutex;
std::unordered_map<uintptr_t, WinMeta> g_windowMetaMap;

void appendUniqueRect(std::vector<QRect>& dst, const QRect& r) {
    if (static_cast<int>(dst.size()) >= kMaxAxNodes) return;
    if (r.width() < kMinValidSize || r.height() < kMinValidSize) return;
    for (const QRect& ex : dst) {
        if (ex == r) return;
    }
    dst.push_back(r);
}

bool readAxRect(AXUIElementRef elem, const mac_coords::DisplayTopology& topo, const QRect& winClip, QRect* rectOut) {
    if (!elem || !rectOut) return false;
    CFTypeRef posVal = nullptr;
    CFTypeRef sizeVal = nullptr;
    if (AXUIElementCopyAttributeValue(elem, kAXPositionAttribute, &posVal) != kAXErrorSuccess || !posVal) {
        if (posVal) CFRelease(posVal);
        return false;
    }
    if (AXUIElementCopyAttributeValue(elem, kAXSizeAttribute, &sizeVal) != kAXErrorSuccess || !sizeVal) {
        CFRelease(posVal);
        if (sizeVal) CFRelease(sizeVal);
        return false;
    }

    CGPoint pt = CGPointZero;
    CGSize sz = CGSizeZero;
    const bool gotPos = (CFGetTypeID(posVal) == AXValueGetTypeID()) &&
                        AXValueGetValue(static_cast<AXValueRef>(posVal), kAXValueTypeCGPoint, &pt);
    const bool gotSz = (CFGetTypeID(sizeVal) == AXValueGetTypeID()) &&
                       AXValueGetValue(static_cast<AXValueRef>(sizeVal), kAXValueTypeCGSize, &sz);
    CFRelease(posVal);
    CFRelease(sizeVal);

    if (!gotPos || !gotSz || sz.width < kMinValidSize || sz.height < kMinValidSize) {
        return false;
    }
    QRect phys = mac_coords::cgRectToPhysical(topo, CGRectMake(pt.x, pt.y, sz.width, sz.height));
    if (!winClip.isEmpty()) {
        phys = phys.intersected(winClip);
    }
    if (phys.width() < kMinValidSize || phys.height() < kMinValidSize) {
        return false;
    }
    *rectOut = phys;
    return true;
}

std::vector<QRect> collectAxRectsForWindow(
    uintptr_t windowId,
    const QPoint& globalPhysPt,
    bool hasPoint) {
    std::vector<QRect> rects;
    if (!AXIsProcessTrusted()) return rects;

    WinMeta meta;
    {
        std::lock_guard<std::mutex> lock(g_winMetaMutex);
        auto it = g_windowMetaMap.find(windowId);
        if (it == g_windowMetaMap.end() || it->second.pid <= 0) return rects;
        meta = it->second;
    }

    @autoreleasepool {
        const mac_coords::DisplayTopology topo = cachedTopology();
        const CGPoint cgPt = mac_coords::physicalPointToCg(topo, globalPhysPt);

        ScopedCf<AXUIElementRef> appElem(AXUIElementCreateApplication(meta.pid));
        if (!appElem.ptr) return rects;

        // Clip strictly to the hovered window's CGWindowBounds rather than kAXFocusedWindowAttribute,
        // which clears or points elsewhere for background windows when WhitePin activates.
        const QRect winClip = meta.physRect;
        if (!winClip.isEmpty()) {
            appendUniqueRect(rects, winClip);
        }

        ScopedCf<AXUIElementRef> startElem;
        if (hasPoint) {
            AXUIElementRef hit = nullptr;
            if (AXUIElementCopyElementAtPosition(appElem.ptr, static_cast<float>(cgPt.x), static_cast<float>(cgPt.y), &hit) != kAXErrorSuccess ||
                !hit) {
                if (hit) {
                    CFRelease(hit);
                    hit = nullptr;
                }
                ScopedCf<AXUIElementRef> sysWide(AXUIElementCreateSystemWide());
                if (sysWide.ptr) {
                    AXUIElementCopyElementAtPosition(sysWide.ptr, static_cast<float>(cgPt.x), static_cast<float>(cgPt.y), &hit);
                }
            }
            if (hit) {
                QRect hr;
                if (readAxRect(hit, topo, winClip, &hr)) {
                    appendUniqueRect(rects, hr);
                }
                // Walk up parent chain to capture intermediate toolbars/panels/splits up to kAXWindowRole
                AXUIElementRef cur = hit;
                CFRetain(cur);
                for (int up = 0; up < 12 && cur; ++up) {
                    CFTypeRef roleVal = nullptr;
                    bool isWindowRole = false;
                    if (AXUIElementCopyAttributeValue(cur, kAXRoleAttribute, &roleVal) == kAXErrorSuccess && roleVal) {
                        isWindowRole = (CFGetTypeID(roleVal) == CFStringGetTypeID()) &&
                                       CFEqual(roleVal, kAXWindowRole);
                        CFRelease(roleVal);
                    }
                    if (isWindowRole) {
                        CFRelease(cur);
                        cur = nullptr;
                        break;
                    }
                    CFTypeRef parentVal = nullptr;
                    if (AXUIElementCopyAttributeValue(cur, kAXParentAttribute, &parentVal) != kAXErrorSuccess || !parentVal) {
                        CFRelease(cur);
                        cur = nullptr;
                        break;
                    }
                    AXUIElementRef pElem = static_cast<AXUIElementRef>(parentVal);
                    QRect pr;
                    if (readAxRect(pElem, topo, winClip, &pr)) {
                        appendUniqueRect(rects, pr);
                    }
                    CFRelease(cur);
                    cur = pElem;
                }
                if (cur) CFRelease(cur);
                startElem.reset(hit);
            }
        }

        if (!startElem.ptr) {
            CFTypeRef winsVal = nullptr;
            if (AXUIElementCopyAttributeValue(appElem.ptr, kAXWindowsAttribute, &winsVal) == kAXErrorSuccess &&
                winsVal && CFGetTypeID(winsVal) == CFArrayGetTypeID()) {
                CFArrayRef arr = static_cast<CFArrayRef>(winsVal);
                const CFIndex total = CFArrayGetCount(arr);
                qint64 bestOverlap = 0;
                AXUIElementRef bestWin = nullptr;
                for (CFIndex i = 0; i < total; ++i) {
                    AXUIElementRef wEl = static_cast<AXUIElementRef>(CFArrayGetValueAtIndex(arr, i));
                    QRect wr;
                    if (!readAxRect(wEl, topo, QRect(), &wr)) continue;
                    const QRect inter = winClip.isEmpty() ? wr : wr.intersected(winClip);
                    const qint64 area = static_cast<qint64>(inter.width()) * inter.height();
                    if (area > bestOverlap) {
                        bestOverlap = area;
                        bestWin = wEl;
                    }
                }
                if (bestWin) {
                    CFRetain(bestWin);
                    startElem.reset(bestWin);
                }
            }
            if (winsVal) CFRelease(winsVal);
        }
        if (!startElem.ptr) {
            CFTypeRef fw = nullptr;
            if (AXUIElementCopyAttributeValue(appElem.ptr, kAXFocusedWindowAttribute, &fw) == kAXErrorSuccess && fw) {
                startElem.reset(static_cast<AXUIElementRef>(fw));
            }
        }
        if (!startElem.ptr) return rects;

        struct Node {
            AXUIElementRef elem;
            int depth;
        };
        std::deque<Node> stack;
        stack.push_back({startElem.retainCopy(), 0});

        const auto startTime = std::chrono::steady_clock::now();
        while (!stack.empty()) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startTime).count();
            if (elapsed > kMaxAxBudgetMs || static_cast<int>(rects.size()) >= kMaxAxNodes) break;

            Node cur = stack.front();
            stack.pop_front();

            if (cur.depth < kMaxAxDepth) {
                CFTypeRef childrenVal = nullptr;
                if (AXUIElementCopyAttributeValue(cur.elem, kAXChildrenAttribute, &childrenVal) == kAXErrorSuccess &&
                    childrenVal && CFGetTypeID(childrenVal) == CFArrayGetTypeID()) {
                    CFArrayRef arr = static_cast<CFArrayRef>(childrenVal);
                    const CFIndex total = CFArrayGetCount(arr);
                    const CFIndex capped = std::min<CFIndex>(total, 120);

                    struct Cand {
                        AXUIElementRef el;
                        qint64 area;
                    };
                    std::vector<Cand> hits;
                    int sibs = 0;
                    for (CFIndex i = 0; i < capped; ++i) {
                        AXUIElementRef ch = static_cast<AXUIElementRef>(CFArrayGetValueAtIndex(arr, i));
                        if (!ch) continue;
                        QRect cr;
                        if (!readAxRect(ch, topo, winClip, &cr)) continue;

                        const qint64 area = static_cast<qint64>(cr.width()) * cr.height();
                        if (hasPoint && cr.adjusted(-2, -2, 2, 2).contains(globalPhysPt)) {
                            appendUniqueRect(rects, cr);
                            CFRetain(ch);
                            hits.push_back({ch, area});
                        } else if (sibs < kMaxSiblingsPerLevel) {
                            appendUniqueRect(rects, cr);
                            ++sibs;
                        }
                    }
                    std::sort(hits.begin(), hits.end(), [](const Cand& a, const Cand& b) { return a.area < b.area; });
                    int pushed = 0;
                    for (auto& h : hits) {
                        if (pushed < 3) {
                            stack.push_front({h.el, cur.depth + 1});
                            ++pushed;
                        } else {
                            CFRelease(h.el);
                        }
                    }
                }
                if (childrenVal) CFRelease(childrenVal);
            }
            CFRelease(cur.elem);
        }

        while (!stack.empty()) {
            CFRelease(stack.front().elem);
            stack.pop_front();
        }
    }
    return rects;
}

}  // namespace

std::vector<DetectedRect> snapshotVisibleWindows(uint32_t excludePid) {
    std::vector<DetectedRect> out;
    @autoreleasepool {
        const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
        CFArrayRef list = CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements,
            kCGNullWindowID);
        if (!list) return out;

        std::unordered_map<uintptr_t, WinMeta> nextMetaMap;
        const CFIndex count = CFArrayGetCount(list);
        out.reserve(static_cast<size_t>(count));

        int zCounter = 0;
        for (CFIndex i = 0; i < count; ++i) {
            NSDictionary* info = (__bridge NSDictionary*)CFArrayGetValueAtIndex(list, i);
            if (!info) continue;

            NSNumber* pidNum = info[(__bridge NSString*)kCGWindowOwnerPID];
            if (pidNum && static_cast<uint32_t>(pidNum.unsignedIntValue) == excludePid) continue;

            NSNumber* layerNum = info[(__bridge NSString*)kCGWindowLayer];
            const int layer = layerNum ? layerNum.intValue : 0;
            if (layer < 0 || layer >= 20) continue;

            NSNumber* alphaNum = info[(__bridge NSString*)kCGWindowAlpha];
            if (alphaNum && alphaNum.doubleValue <= 0.01) continue;

            NSDictionary* boundsDict = info[(__bridge NSString*)kCGWindowBounds];
            CGRect cgBounds = CGRectZero;
            if (!boundsDict || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)boundsDict, &cgBounds)) {
                continue;
            }
            const QRect phys = mac_coords::cgRectToPhysical(topo, cgBounds);
            if (phys.width() < kMinValidSize || phys.height() < kMinValidSize) continue;

            NSNumber* winIdNum = info[(__bridge NSString*)kCGWindowNumber];
            const uintptr_t wid = winIdNum ? static_cast<uintptr_t>(winIdNum.unsignedLongLongValue) : 0;
            if (wid == 0) continue;

            DetectedRect dr;
            dr.physicalRect = phys;
            dr.hwnd = wid;
            dr.zOrder = zCounter++;
            dr.isSubElement = false;
            NSString* ownerName = info[(__bridge NSString*)kCGWindowOwnerName];
            NSString* winName = info[(__bridge NSString*)kCGWindowName];
            const QString qOwner = ownerName ? QString::fromNSString(ownerName).trimmed() : QString();
            const QString qName = winName ? QString::fromNSString(winName).trimmed() : QString();
            dr.title = (!qOwner.isEmpty() && !qName.isEmpty() && qOwner != qName)
                ? QStringLiteral("%1 · %2").arg(qOwner, qName)
                : (!qName.isEmpty() ? qName : qOwner);
            out.push_back(dr);

            if (pidNum) {
                nextMetaMap[wid] = {static_cast<pid_t>(pidNum.intValue), phys};
            }
        }
        CFRelease(list);

        std::lock_guard<std::mutex> lock(g_winMetaMutex);
        g_windowMetaMap = std::move(nextMetaMap);
    }
    return out;
}

bool queryWindowBounds(
    uintptr_t hwndVal,
    QRect* physRectOut,
    QRect* logicalRectOut,
    bool* minimizedOut) {
    if (hwndVal == 0) return false;
    @autoreleasepool {
        CFArrayRef list = CGWindowListCopyWindowInfo(
            kCGWindowListOptionIncludingWindow,
            static_cast<CGWindowID>(hwndVal));
        if (!list) return false;
        const CFIndex count = CFArrayGetCount(list);
        if (count <= 0) {
            CFRelease(list);
            return false;
        }
        NSDictionary* info = (__bridge NSDictionary*)CFArrayGetValueAtIndex(list, 0);
        NSNumber* onScreenNum = info[(__bridge NSString*)kCGWindowIsOnscreen];
        const bool isOnScreen = onScreenNum ? onScreenNum.boolValue : YES;
        if (minimizedOut) *minimizedOut = !isOnScreen;
        NSDictionary* boundsDict = info[(__bridge NSString*)kCGWindowBounds];
        CGRect cgBounds = CGRectZero;
        const bool gotBounds = boundsDict &&
            CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)boundsDict, &cgBounds);
        CFRelease(list);
        if (!gotBounds || cgBounds.size.width < kMinValidSize || cgBounds.size.height < kMinValidSize) {
            return false;
        }
        if (physRectOut) {
            const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
            *physRectOut = mac_coords::cgRectToPhysical(topo, cgBounds);
        }
        if (logicalRectOut) {
            *logicalRectOut = QRect(
                qRound(cgBounds.origin.x),
                qRound(cgBounds.origin.y),
                std::max(1, qRound(cgBounds.size.width)),
                std::max(1, qRound(cgBounds.size.height)));
        }
        return true;
    }
}

QString queryWindowTitle(uintptr_t hwndVal) {
    if (hwndVal == 0) return {};
    @autoreleasepool {
        CFArrayRef list = CGWindowListCopyWindowInfo(
            kCGWindowListOptionIncludingWindow,
            static_cast<CGWindowID>(hwndVal));
        if (!list || CFArrayGetCount(list) <= 0) {
            if (list) CFRelease(list);
            return {};
        }
        NSDictionary* info = (__bridge NSDictionary*)CFArrayGetValueAtIndex(list, 0);
        NSString* ownerName = info[(__bridge NSString*)kCGWindowOwnerName];
        NSString* winName = info[(__bridge NSString*)kCGWindowName];
        const QString qOwner = ownerName ? QString::fromNSString(ownerName).trimmed() : QString();
        const QString qName = winName ? QString::fromNSString(winName).trimmed() : QString();
        CFRelease(list);
        return (!qOwner.isEmpty() && !qName.isEmpty() && qOwner != qName)
            ? QStringLiteral("%1 · %2").arg(qOwner, qName)
            : (!qName.isEmpty() ? qName : qOwner);
    }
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
    std::unordered_map<uintptr_t, std::chrono::steady_clock::time_point> lastProbeTime;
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
        if (worker.joinable()) worker.join();
    }

    void workerLoop() {
        while (true) {
            Probe probe;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return stop || hasPendingProbe; });
                if (stop) break;
                probe = std::move(pendingProbe);
                hasPendingProbe = false;
            }

            std::vector<QRect> collected = collectAxRectsForWindow(probe.hwnd, probe.pt, probe.hasPoint);
            bool notify = false;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (!stop && probe.generation == generation) {
                    auto& dst = cache[probe.hwnd];
                    for (const QRect& r : collected) {
                        appendUniqueRect(dst, r);
                    }
                    notify = !collected.empty();
                }
            }
            if (notify && probe.onReady) {
                probe.onReady();
            }
        }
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
    m_impl->lastProbeTime.clear();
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
        const auto now = std::chrono::steady_clock::now();
        auto it = m_impl->lastProbedPt.find(hwnd);
        auto tIt = m_impl->lastProbeTime.find(hwnd);
        const bool tooClose = (it != m_impl->lastProbedPt.end()) &&
                              ((it->second - globalPhysPt).manhattanLength() < 16) &&
                              m_impl->cache.contains(hwnd);
        const bool tooSoon = (tIt != m_impl->lastProbeTime.end()) &&
                             (std::chrono::duration_cast<std::chrono::milliseconds>(now - tIt->second).count() < 90);
        if (tooClose || tooSoon) {
            return;
        }
        m_impl->lastProbedPt[hwnd] = globalPhysPt;
        m_impl->lastProbeTime[hwnd] = now;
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
