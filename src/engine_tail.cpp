
// ---- Meridien engine: WebCore page on a dedicated thread -------------------------------------------------------

#include "meridien_engine.h"
#include <pthread.h>
#include <string>
#include <vector>
#include <cmath>
#include <string.h>
#include <wtf/RunLoop.h>
#include <WebCore/Settings.h>
#include <WebCore/ScrollTypes.h>
#include <WebCore/ScriptController.h>
#include <WebCore/JSDOMWindowBase.h>
#include <WebCore/EmptyFrameLoaderClient.h>
#include <WebCore/HTMLBodyElement.h>
#include <WebCore/HTMLTextAreaElement.h>
#include <WebCore/Element.h>
#include <WebCore/CurlContext.h>
#include <WebCore/CurlRequestScheduler.h>
#include <WebCore/BackForwardClient.h>
#include <WebCore/HistoryItem.h>
#include <WebCore/PlatformKeyboardEvent.h>
#include <WebCore/HTMLTextFormControlElement.h>
#include "TypingCommand.h"
#include <WebCore/SelectionRestorationMode.h>
#include <WebCore/FocusController.h>
#include <WebCore/PlatformMouseEvent.h>
#include <WebCore/EventHandler.h>
#include <WebCore/HandleUserInputEventResult.h>
#include <WebCore/Editor.h>
#include <WebCore/HTMLNames.h>
#include <WebCore/HitTestResult.h>
#include <WebCore/HitTestRequest.h>
#include <WebCore/CSSComputedStyleDeclaration.h>
#include <WebCore/CSSPropertyNames.h>
#include <WebCore/ElementInlines.h>
#include <WebCore/VisibleSelection.h>
#include <WebCore/VisiblePosition.h>
#include <WebCore/FrameSelection.h>
#include <WebCore/MouseEventTypes.h>
#include <WebCore/HTMLElement.h>
#include <WebCore/FrameNetworkingContext.h>
#include <WebCore/NetworkStorageSession.h>
#include <WebCore/StorageSessionProvider.h>
#include <WebCore/CookieJar.h>
#include <WebCore/ThreadGlobalData.h>
#include <WebCore/CurlRequest.h>
#include <WebCore/CurlRequestClient.h>
#include <WebCore/CurlResponse.h>
#include <WebCore/SharedBuffer.h>
#include <WebCore/SameSiteInfo.h>
#include <WebCore/HTTPHeaderNames.h>
#include <WebCore/NetworkLoadMetrics.h>
#include <WebCore/CertificateInfo.h>
#include <sys/stat.h>
#include <stdio.h>
#include <errno.h>
#include <WebCore/FrameLoadRequest.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/MIMETypeRegistry.h>
#include <WebCore/ResourceResponse.h>
#include <WebCore/ResourceError.h>
#include <WebCore/HistoryController.h>
#include <WebCore/HTMLFrameOwnerElement.h>
#include <WebCore/BitmapImage.h>
#include <WebCore/NativeImage.h>
#include <WebCore/LinkIcon.h>
#include <cairo.h>
#include <WebCore/FrameTreeSyncData.h>
#include <WebCore/FrameIdentifier.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/BackForwardController.h>
#include <string>

extern "C" void sanpTrace(const char*);

namespace {

struct EngineState {
    cairo_surface_t* surface { nullptr };
    int width { 0 };
    int height { 0 };
    pthread_mutex_t lock;
    pthread_mutex_t readyLock;
    pthread_cond_t readyCond;
    bool ready { false };
    MrdFrameCallback callback { nullptr };
    void* callbackArg { nullptr };
    int busyTicks { 0 };
    pthread_t thread;
    bool hasFrame { false };
};

// One browser tab: its own page (and so its own history), load state and error.
struct Tab {
    RefPtr<Page> page;
    int textFocus { 0 };
    int errorKind { 21 };
    int state { 0 };            // 0 idle, 1 loading, 2 failed
    std::string url;
    std::string title;
    std::string error;
    bool canBack { false };
    bool canForward { false };
    std::vector<unsigned char> icon;   // 16x16 BGRA (premultiplied) favicon, empty when the page has none
};

EngineState g;
std::vector<Tab*> tabs;
Tab* cur = nullptr;
Tab* creatingTab = nullptr;
float zoomFactor = 1.0f;
int darkMode = -1;   // -1 not told yet, 0 light, 1 dark: what pages see as prefers-color-scheme

void paintFrame();

NetworkStorageSession* sanpStorageSession()
{
    static NetworkStorageSession* session = new NetworkStorageSession(PAL::SessionID::legacyPrivateSessionID());
    return session;
}

// The page's history list (back / forward).
class SanpBackForwardList final : public BackForwardClient {
public:
    void addItem(Ref<HistoryItem>&& item) final
    {
        if (m_current + 1 < static_cast<int>(m_items.size()))
            m_items.shrink(m_current + 1);
        m_items.append(WTF::move(item));
        if (m_items.size() > 100)
            m_items.removeAt(0);
        m_current = static_cast<int>(m_items.size()) - 1;
    }
    void setChildItem(BackForwardFrameItemIdentifier, Ref<HistoryItem>&&) final { }
    void goToItem(HistoryItem& item) final
    {
        for (size_t i = 0; i < m_items.size(); ++i) {
            if (m_items[i].ptr() == &item) {
                m_current = static_cast<int>(i);
                return;
            }
        }
    }
    Vector<Ref<HistoryItem>> allItems(FrameIdentifier) final { return m_items; }
    RefPtr<HistoryItem> itemAtIndex(int index, FrameIdentifier) final
    {
        int at = m_current + index;
        if (m_current < 0 || at < 0 || at >= static_cast<int>(m_items.size()))
            return nullptr;
        return m_items[at].ptr();
    }
    unsigned backListCount() const final { return m_current > 0 ? m_current : 0; }
    unsigned forwardListCount() const final { return m_current >= 0 ? static_cast<int>(m_items.size()) - 1 - m_current : 0; }
    bool containsItem(const HistoryItem& item) const final
    {
        for (auto& i : m_items) {
            if (i.ptr() == &item)
                return true;
        }
        return false;
    }
    void close() final { m_items.clear(); m_current = -1; }
private:
    Vector<Ref<HistoryItem>> m_items;
    int m_current { -1 };
};

class SanpStorageSessionProvider final : public StorageSessionProvider {
    NetworkStorageSession* storageSession() const final { return sanpStorageSession(); }
};

class SanpNetContext final : public FrameNetworkingContext {
public:
    static Ref<SanpNetContext> create(LocalFrame* frame) { return adoptRef(*new SanpNetContext(frame)); }
private:
    explicit SanpNetContext(LocalFrame* frame) : FrameNetworkingContext(frame) { }
    NetworkStorageSession* storageSession() const final { return sanpStorageSession(); }
};


// ---- downloads --------------------------------------------------------------------------------------------------
// A download is its own curl request (through the shared network thread) written to a file in the Downloads drawer.
struct DlState {
    std::string name;
    long long total { -1 };
    long long got { 0 };
    int state { 0 };            // 0 none yet, 1 downloading, 2 finished, 3 failed
    int active { 0 };
    long long startedMs { -1 };
    long long lastSignalMs { 0 };
};
DlState dl;   // guarded by g.lock
struct DlItem { std::string name; long long total { -1 }; long long got { 0 }; int state { 1 }; };
std::vector<DlItem> dlItems;   // every download of this session, guarded by g.lock

long long nowMs() { return static_cast<long long>(MonotonicTime::now().secondsSinceEpoch().seconds() * 1000.0); }

void signalUI()
{
    if (g.callback)
        g.callback(g.callbackArg);
}

// Links that ask for a new window (target=_blank): the page is opened in a new tab by the interface.
static std::string pendingNewTabUrl;
static pthread_mutex_t pendingNewTabMutex = PTHREAD_MUTEX_INITIALIZER;

std::string cleanFileName(const std::string& in)
{
    std::string out;
    for (unsigned char c : in) {
        if (c < 32 || c == '/' || c == ':' || c == '\\' || c == '?' || c == '*' || c == '"' || c == '<' || c == '>' || c == '|' || c == '#')
            c = '_';
        out += static_cast<char>(c);
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' '))
        out.pop_back();
    while (!out.empty() && out[0] == ' ')
        out.erase(0, 1);
    if (out.size() > 100) {
        size_t dot = out.rfind('.');
        std::string ext = (dot != std::string::npos && out.size() - dot < 12) ? out.substr(dot) : std::string();
        out = out.substr(0, 100 - ext.size()) + ext;
    }
    if (out.empty())
        out = "download";
    return out;
}

bool fileExists(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    fclose(f);
    return true;
}

// The Downloads drawer is only created when it is not there yet; an existing one is left alone.
std::string downloadsDrawer()
{
    static const char* drawer = "SYS:Downloads";
    if (!fileExists(drawer))
        mkdir(drawer, 0777);
    return drawer;
}

std::string uniqueFilePath(const std::string& drawer, const std::string& name)
{
    std::string path = drawer + "/" + name;
    if (!fileExists(path))
        return path;
    size_t dot = name.rfind('.');
    std::string stem = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
    std::string ext = dot == std::string::npos || dot == 0 ? std::string() : name.substr(dot);
    for (int i = 2; i < 1000; ++i) {
        path = drawer + "/" + stem + " (" + std::to_string(i) + ")" + ext;
        if (!fileExists(path))
            return path;
    }
    return drawer + "/" + stem + ext;
}

// While the start animation plays the interface is told to redraw about 25 times a second.
void downloadAnimTick()
{
    signalUI();
    pthread_mutex_lock(&g.lock);
    long long t = nowMs() - dl.startedMs;
    pthread_mutex_unlock(&g.lock);
    if (t < 2700)
        RunLoop::mainSingleton().dispatchAfter(Seconds(0.04), [] { downloadAnimTick(); });
}

// Fast redraws for the page reveal (fade in and unblur): about 25 a second for the asked time.
static long long pulseUntil = 0;
static void pulseTick()
{
    signalUI();
    if (nowMs() < pulseUntil)
        RunLoop::mainSingleton().dispatchAfter(Seconds(0.04), [] { pulseTick(); });
}

extern "C" void mrd_engine_pulse(int ms)
{
    RunLoop::mainSingleton().dispatch([ms] {
        bool running = nowMs() < pulseUntil;
        pulseUntil = nowMs() + ms;
        if (!running)
            pulseTick();
    });
}

class SanpDownload final : public ThreadSafeRefCounted<SanpDownload>, public CurlRequestClient {
public:
    static void begin(ResourceRequest&& request, const String& suggestedName)
    {
        Ref download = adoptRef(*new SanpDownload(suggestedName));
        download->m_self = download.ptr();
        pthread_mutex_lock(&g.lock);
        dl.active++;
        dl.state = 1;
        dl.name = download->m_suggested.utf8().data();
        dl.total = -1;
        dl.got = 0;
        dl.startedMs = nowMs();
        download->m_index = dlItems.size();
        { DlItem it; it.name = dl.name; dlItems.push_back(it); }
        pthread_mutex_unlock(&g.lock);
        g.busyTicks = 40;
        downloadAnimTick();
        download->send(WTF::move(request));
    }

    void ref() const final { ThreadSafeRefCounted::ref(); }
    void deref() const final { ThreadSafeRefCounted::deref(); }

private:
    explicit SanpDownload(const String& suggested) : m_suggested(suggested) { }

    void send(ResourceRequest&& request)
    {
        m_current = WTF::move(request);
        if (auto* session = sanpStorageSession()) {
            auto cookies = session->cookieRequestHeaderFieldValue(m_current.firstPartyForCookies(), SameSiteInfo::create(m_current), m_current.url(), std::nullopt, std::nullopt, m_current.url().protocolIs("https"_s) ? IncludeSecureCookies::Yes : IncludeSecureCookies::No, ApplyTrackingPrevention::No, ShouldRelaxThirdPartyCookieBlocking::No, IsKnownCrossSiteTracker::No);
            if (!cookies.first.isEmpty())
                m_current.setHTTPHeaderField(HTTPHeaderName::Cookie, cookies.first);
        }
        { auto u = std::string("download: ") + m_current.url().string().utf8().data(); sanpTrace(u.c_str()); }
        Ref curl = CurlRequest::create(m_current, *this);
        m_curl = curl.ptr();
        curl->resume();
    }

    void finishWith(int state)
    {
        if (m_file) {
            fclose(m_file);
            m_file = nullptr;
        }
        if (state == 3 && !m_path.empty())
            remove(m_path.c_str());
        pthread_mutex_lock(&g.lock);
        if (dl.active > 0)
            dl.active--;
        dl.state = state;
        if (m_index < dlItems.size())
            dlItems[m_index].state = state;
        pthread_mutex_unlock(&g.lock);
        g.busyTicks = 40;
        signalUI();
        m_curl = nullptr;
        m_self = nullptr;       // the download ends here
    }

    void curlDidSendData(CurlRequest&, unsigned long long, unsigned long long) final { }

    void curlDidReceiveResponse(CurlRequest& request, CurlResponse&& curlResponse) final
    {
        if (&request != m_curl.get())
            return;
        for (auto& line : curlResponse.headers) {
            if (line.startsWithIgnoringASCIICase("set-cookie:"_s))
                sanpStorageSession()->setCookiesFromHTTPResponse(m_current.firstPartyForCookies(), m_current.url(), line.substring(11).trim(isASCIIWhitespace));
        }
        ResourceResponse response(curlResponse);
        int status = response.httpStatusCode();
        String location = response.httpHeaderField(HTTPHeaderName::Location);
        if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && !location.isEmpty() && m_redirects < 20) {
            ++m_redirects;
            ResourceRequest next = m_current;
            next.setURL(URL(response.url(), location));
            if ((status == 301 || status == 302 || status == 303) && next.httpMethod() != "GET"_s && next.httpMethod() != "HEAD"_s) {
                next.setHTTPMethod("GET"_s);
                next.setHTTPBody(nullptr);
            }
            Ref old = request;
            old->invalidateClient();
            old->cancel();
            send(WTF::move(next));
            return;
        }
        { char m[200]; snprintf(m, sizeof m, "download: response status=%d len=%lld", status, (long long)response.expectedContentLength()); sanpTrace(m); }
        if (status >= 400) {
            Ref old = request;
            old->invalidateClient();
            old->cancel();
            finishWith(3);
            return;
        }

        String name = response.suggestedFilename();
        if (name.isEmpty())
            name = m_suggested;
        if (name.isEmpty()) {
            auto path = response.url().lastPathComponent();
            name = path.isEmpty() ? String("download"_s) : path.toString();
        }
        std::string drawer = downloadsDrawer();
        m_path = uniqueFilePath(drawer, cleanFileName(name.utf8().data()));
        m_file = fopen(m_path.c_str(), "wb");
        { std::string m = "download: open " + m_path + (m_file ? " ok" : (" FAILED errno=" + std::to_string(errno))); sanpTrace(m.c_str()); }
        if (!m_file) {
            Ref old = request;
            old->invalidateClient();
            old->cancel();
            finishWith(3);
            return;
        }
        pthread_mutex_lock(&g.lock);
        dl.name = m_path.substr(m_path.rfind('/') + 1);
        dl.total = response.expectedContentLength() > 0 ? response.expectedContentLength() : -1;
        if (m_index < dlItems.size()) {
            dlItems[m_index].name = dl.name;
            dlItems[m_index].total = dl.total;
        }
        pthread_mutex_unlock(&g.lock);
        request.completeDidReceiveResponse();
    }

    void curlDidReceiveData(CurlRequest& request, Ref<SharedBuffer>&& buffer) final
    {
        if (&request != m_curl.get() || !m_file)
            return;
        for (auto& segment : buffer.get())
            fwrite(segment.segment->span().data(), 1, segment.segment->span().size(), m_file);
        pthread_mutex_lock(&g.lock);
        dl.got += buffer->size();
        if (m_index < dlItems.size())
            dlItems[m_index].got += buffer->size();
        long long t = nowMs();
        bool signal = t - dl.lastSignalMs > 200;
        if (signal)
            dl.lastSignalMs = t;
        pthread_mutex_unlock(&g.lock);
        if (signal) {
            g.busyTicks = 10;
            signalUI();
        }
    }

    void curlDidComplete(CurlRequest& request, NetworkLoadMetrics&&) final
    {
        if (&request != m_curl.get())
            return;
        finishWith(2);
    }

    void curlDidFailWithError(CurlRequest& request, ResourceError&& error, CertificateInfo&&) final
    {
        if (&request != m_curl.get())
            return;
        { std::string m = "download: curl error " + std::to_string(error.errorCode()) + " " + error.localizedDescription().utf8().data(); sanpTrace(m.c_str()); }
        finishWith(3);
    }

    String m_suggested;
    ResourceRequest m_current;
    RefPtr<CurlRequest> m_curl;
    RefPtr<SanpDownload> m_self;
    FILE* m_file { nullptr };
    std::string m_path;
    int m_redirects { 0 };
    size_t m_index { 0 };
};

void updateHistoryState(Tab& t)
{
    if (!t.page)
        return;
    t.canBack = t.page->backForward().canGoBackOrForward(-1);
    t.canForward = t.page->backForward().canGoBackOrForward(1);
}

// Decodes a favicon (ICO, PNG, GIF, JPEG, WebP...) and keeps it as 16x16 BGRA for the tab strip.
static void storeFavicon(Tab* tab, FragmentedSharedBuffer& data)
{
    bool alive = false;
    for (Tab* t : tabs) if (t == tab) alive = true;
    if (!alive)
        return;
    Ref image = BitmapImage::create();
    image->setData(RefPtr<FragmentedSharedBuffer> { &data }, true);
    RefPtr native = image->currentNativeImage();
    if (!native) { sanpTrace("favicon: decode failed"); return; }
    cairo_surface_t* src = native->platformImage().get();
    if (!src || cairo_surface_status(src) != CAIRO_STATUS_SUCCESS) { sanpTrace("favicon: no surface"); return; }
    int sw = cairo_image_surface_get_width(src), sh = cairo_image_surface_get_height(src);
    if (sw <= 0 || sh <= 0) { sanpTrace("favicon: empty"); return; }
    cairo_surface_t* dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 16);
    cairo_t* cr = cairo_create(dst);
    cairo_scale(cr, 16.0 / sw, 16.0 / sh);
    cairo_set_source_surface(cr, src, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(dst);
    std::vector<unsigned char> px(16 * 16 * 4);
    int stride = cairo_image_surface_get_stride(dst);
    for (int y = 0; y < 16; y++)
        memcpy(px.data() + y * 64, cairo_image_surface_get_data(dst) + y * stride, 64);
    cairo_surface_destroy(dst);
    pthread_mutex_lock(&g.lock);
    tab->icon = std::move(px);
    pthread_mutex_unlock(&g.lock);
    g.busyTicks = 10;
    signalUI();
    char m[64]; snprintf(m, sizeof m, "favicon: stored %dx%d", sw, sh); sanpTrace(m);
}

class SanpFrameClient final : public EmptyFrameLoaderClient {
public:
    SanpFrameClient(LocalFrame& frame, FrameLoader& loader, Tab* tab) : EmptyFrameLoaderClient(loader), m_frame(frame), m_tab(tab) { }
private:
    Ref<FrameNetworkingContext> createNetworkingContext() override { sanpTrace("client: createNetworkingContext"); return SanpNetContext::create(&m_frame); }
    // <iframe>/<frame>: without this the page never gets its subframes (DuckDuckGo's result links navigate through one).
    RefPtr<LocalFrame> createFrame(const AtomString& name, HTMLFrameOwnerElement& ownerElement) override
    {
        sanpTrace("client: createFrame");
        RefPtr<Page> page = m_tab->page;
        if (!page)
            return nullptr;
        auto sandbox = ownerElement.sandboxFlags();
        sandbox.add(m_frame.effectiveSandboxFlags());
        auto referrerPolicy = ownerElement.referrerPolicy();
        if (RefPtr top = page->localTopDocument(); referrerPolicy == ReferrerPolicy::EmptyString && top)
            referrerPolicy = top->referrerPolicy();
        Tab* tab = m_tab;
        auto child = LocalFrame::createSubframe(*page, [tab](LocalFrame& frame, FrameLoader& loader) -> UniqueRef<LocalFrameLoaderClient> {
            return makeUniqueRefWithoutRefCountedCheck<SanpFrameClient>(frame, loader, tab);
        }, generateFrameIdentifier(), sandbox, referrerPolicy, ownerElement, FrameTreeSyncData::create());
        child->tree().setSpecifiedName(name);
        child->init();
        return child;
    }
    void getLoadDecisionForIcons(const Vector<std::pair<LinkIcon&, uint64_t>>& icons) override
    {
        RefPtr loader = m_frame.loader().documentLoader();
        if (!loader)
            return;
        // one icon is enough: the first favicon the decoder can read (no SVG), else the first touch icon
        int pick = -1;
        for (size_t i = 0; i < icons.size() && pick < 0; i++) {
            auto& icon = icons[i].first;
            bool svg = icon.mimeType.containsIgnoringASCIICase("svg"_s) || icon.url.path().endsWithIgnoringASCIICase(".svg"_s);
            if (icon.type == LinkIconType::Favicon && !svg)
                pick = static_cast<int>(i);
        }
        for (size_t i = 0; i < icons.size() && pick < 0; i++) {
            auto& icon = icons[i].first;
            if (!icon.url.path().endsWithIgnoringASCIICase(".svg"_s))
                pick = static_cast<int>(i);
        }
        Tab* tab = m_tab;
        for (size_t i = 0; i < icons.size(); i++) {
            bool take = static_cast<int>(i) == pick;
            if (take) { auto u = std::string("favicon: load ") + icons[i].first.url.string().utf8().data(); sanpTrace(u.c_str()); }
            loader->didGetLoadDecisionForIcon(take, icons[i].second, [tab](FragmentedSharedBuffer* buffer) {
                if (buffer)
                    storeFavicon(tab, *buffer);
            });
        }
    }
    void transitionToCommittedForNewPage(InitializingIframe) override
    {
        if (m_frame.isMainFrame())
            return;
        // A subframe's view is sized by the <iframe> element's renderer afterwards.
        m_frame.createView(IntSize(), Color::transparentBlack, IntSize(), false, ScrollbarMode::AlwaysOff, false, ScrollbarMode::AlwaysOff, false);
    }
    void dispatchDecidePolicyForNewWindowAction(const NavigationAction&, const ResourceRequest& request, FormState*, const String&, std::optional<HitTestResult>&&, FramePolicyFunction&& function) override
    {
        sanpTrace("client: policy new window");
        std::string u = request.url().string().utf8().data();
        if (!u.empty()) {
            pthread_mutex_lock(&pendingNewTabMutex);
            pendingNewTabUrl = u;
            pthread_mutex_unlock(&pendingNewTabMutex);
            signalUI();
        }
        function(PolicyAction::Ignore);
    }
    void dispatchDecidePolicyForNavigationAction(const NavigationAction&, const ResourceRequest&, const ResourceResponse&, FormState*, const String&, std::optional<NavigationIdentifier>, std::optional<HitTestResult>&&, bool, NavigationUpgradeToHTTPSBehavior, SandboxFlags, PolicyDecisionMode, FramePolicyFunction&& function) override { sanpTrace("client: policy nav"); function(PolicyAction::Use); }
    void dispatchDecidePolicyForResponse(const ResourceResponse& response, const ResourceRequest&, const String&, FramePolicyFunction&& function) override
    {
        sanpTrace("client: policy response");
        // Attachments and types the page cannot show are saved to the Downloads drawer instead.
        bool download = response.isAttachment() || (!response.mimeType().isEmpty() && !MIMETypeRegistry::canShowMIMEType(response.mimeType()));
        function(download ? PolicyAction::Download : PolicyAction::Use);
    }
    void convertMainResourceLoadToDownload(DocumentLoader*, const ResourceRequest& request, const ResourceResponse& response) override { SanpDownload::begin(ResourceRequest(request), response.suggestedFilename()); }
    void startDownload(const ResourceRequest& request, const String& suggestedName, FromDownloadAttribute) override { SanpDownload::begin(ResourceRequest(request), suggestedName); }
    void committedLoad(DocumentLoader* loader, const SharedBuffer& data) override { sanpTrace("client: committedLoad"); loader->commitData(data); }
    String userAgent(const URL&) const override { return "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/27.3 Safari/605.1.15"_s; }
    RefPtr<HistoryItem> createHistoryItemTree(bool clipAtTarget, BackForwardItemIdentifier itemID) const override { return m_frame.loader().history().createItemTree(m_frame, clipAtTarget, itemID); }
    ShouldGoToHistoryItem shouldGoToHistoryItem(HistoryItem&, IsSameDocumentNavigation) const override { return ShouldGoToHistoryItem::Yes; }
    bool canHandleRequest(const ResourceRequest&) const override { return true; }
    bool canShowMIMEType(const String& mime) const override { return MIMETypeRegistry::canShowMIMEType(mime); }
    bool canShowMIMETypeAsHTML(const String& mime) const override { return MIMETypeRegistry::isSupportedNonImageMIMEType(mime); }
    void dispatchDidStartProvisionalLoad() override
    {
        sanpTrace("client: didStartProvisional");
        if (!m_frame.isMainFrame()) { g.busyTicks = 40; return; }
        pthread_mutex_lock(&g.lock);
        m_tab->state = 1;
        m_tab->error.clear();
        pthread_mutex_unlock(&g.lock);
        g.busyTicks = 40;
    }
    void dispatchDidCommitLoad(std::optional<HasInsecureContent>, std::optional<UsedLegacyTLS>, std::optional<WasPrivateRelayed>) override
    {
        if (!m_frame.isMainFrame()) { g.busyTicks = 40; return; }
        pthread_mutex_lock(&g.lock);
        m_tab->url = std::string(m_frame.document()->url().string().utf8().data());
        m_tab->title.clear();
        m_tab->icon.clear();
        updateHistoryState(*m_tab);
        pthread_mutex_unlock(&g.lock);
        g.busyTicks = 40;
    }
    void dispatchDidReceiveTitle(const StringWithDirection& title) override
    {
        if (!m_frame.isMainFrame())
            return;
        pthread_mutex_lock(&g.lock);
        m_tab->title = std::string(title.string.utf8().data());
        pthread_mutex_unlock(&g.lock);
    }
    void dispatchDidFinishLoad() override
    {
        sanpTrace("client: didFinishLoad");
        if (!m_frame.isMainFrame()) { g.busyTicks = 40; return; }
        pthread_mutex_lock(&g.lock);
        m_tab->state = 0;
        updateHistoryState(*m_tab);
        pthread_mutex_unlock(&g.lock);
        g.busyTicks = 40;
    }
    void dispatchDidFailLoad(const ResourceError& error) override { fail(error); }
    void dispatchDidFailProvisionalLoad(const ResourceError& error, WillContinueLoading, WillInternallyHandleFailure) override { fail(error); }
    void fail(const ResourceError& error)
    {
        sanpTrace("client: fail");
        if (!m_frame.isMainFrame()) { g.busyTicks = 40; return; }
        pthread_mutex_lock(&g.lock);
        m_tab->state = (error.isCancellation() || (error.domain() == "SanpOS"_s && error.errorCode() == 5)) ? 0 : 2;  // 5: load interrupted because it became a download
        {
            // which of the error-page illustrations fits (index into the artwork sheet, see meridien_ui.c)
            int code = error.errorCode();
            bool curl = error.domain() != "SanpOS"_s;
            int kind = 21;
            if (!curl && code == 8) kind = 18;
            else if (curl) {
                switch (code) {
                case 1: case 3: kind = 16; break;
                case 28: kind = 19; break;
                case 47: kind = 18; break;
                case 51: case 58: case 59: case 60: case 64: case 66: case 77: case 82: case 83: case 90: case 91: kind = 0; break;
                case 35: case 53: case 54: case 55: case 56: case 57: case 61: case 80: kind = 20; break;
                default: kind = 21; break;
                }
            }
            m_tab->errorKind = kind;
        }
        m_tab->error = std::string(error.localizedDescription().utf8().data());
        if (m_tab->error.empty())
            m_tab->error = "The page could not be loaded";
        pthread_mutex_unlock(&g.lock);
        g.busyTicks = 40;
    }

    LocalFrame& m_frame;
    Tab* m_tab;
};

// ---- inspect mode ------------------------------------------------------------------------------------------------
static bool inspectOn = false;
static RefPtr<Element> inspHover, inspSel;
static std::string inspInfo;     // guarded by g.lock

static std::string elementLabel(Element& el)
{
    std::string t = el.localName().string().utf8().data();
    auto id = el.getIdAttribute();
    if (!id.isEmpty()) { t += "#"; t += id.string().utf8().data(); }
    auto cls = el.getAttribute(HTMLNames::classAttr);
    if (!cls.isEmpty()) {
        std::string c = cls.string().utf8().data();
        for (auto& ch : c) if (ch == ' ') ch = '.';
        t += "."; t += c;
    }
    return t;
}

static void paintInspectOverlay(cairo_t* cr)
{
    auto box = [&](Element* el, double r, double gr, double b, bool label) {
        if (!el || !el->isConnected())
            return;
        IntRect rect = el->boundingBoxInRootViewCoordinates();
        if (rect.isEmpty())
            return;
        cairo_set_source_rgba(cr, r, gr, b, 0.28);
        cairo_rectangle(cr, rect.x(), rect.y(), rect.width(), rect.height());
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, r, gr, b, 1.0);
        cairo_set_line_width(cr, 2);
        cairo_stroke(cr);
        if (label) {
            std::string t = elementLabel(*el) + "   " + std::to_string(rect.width()) + " x " + std::to_string(rect.height());
            cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 12);
            cairo_text_extents_t ex;
            cairo_text_extents(cr, t.c_str(), &ex);
            double ly = rect.y() >= 24 ? rect.y() - 22 : rect.y() + rect.height() + 4;
            cairo_set_source_rgba(cr, 0.08, 0.09, 0.11, 0.92);
            cairo_rectangle(cr, rect.x(), ly, ex.x_advance + 16, 20);
            cairo_fill(cr);
            cairo_set_source_rgba(cr, 1, 1, 1, 1);
            cairo_move_to(cr, rect.x() + 8, ly + 14);
            cairo_show_text(cr, t.c_str());
        }
    };
    box(inspSel.get(), 0.24, 0.47, 1.0, false);
    box(inspHover.get(), 0.21, 0.77, 0.71, true);
}

static void buildInspectInfo(Element& el)
{
    std::string info;
    IntRect rect = el.boundingBoxInRootViewCoordinates();
    info += "<" + elementLabel(el) + ">   " + std::to_string(rect.width()) + " x " + std::to_string(rect.height()) + "   at " + std::to_string(rect.x()) + ", " + std::to_string(rect.y()) + "\n";
    std::string path;
    int depth = 0;
    for (RefPtr<Element> e = &el; e && depth < 8; e = e->parentElement(), ++depth)
        path = elementLabel(*e) + (path.empty() ? std::string() : " > " + path);
    info += "path: " + path + "\n";
    {
        auto style = CSSComputedStyleDeclaration::create(el, std::optional<Style::PseudoElementIdentifier> { });
        struct P { CSSPropertyID id; const char* name; };
        static const P props[] = { { CSSPropertyDisplay, "display" }, { CSSPropertyPosition, "position" }, { CSSPropertyColor, "color" }, { CSSPropertyBackgroundColor, "background" },
            { CSSPropertyFontFamily, "font-family" }, { CSSPropertyFontSize, "font-size" }, { CSSPropertyFontWeight, "font-weight" }, { CSSPropertyMarginTop, "margin-top" }, { CSSPropertyPaddingTop, "padding-top" } };
        std::string line;
        for (const auto& p : props) {
            std::string v = style->getPropertyValue(p.id).utf8().data();
            std::string item = std::string(p.name) + ": " + v + "   ";
            if (line.size() + item.size() > 100) { info += line + "\n"; line.clear(); }
            line += item;
        }
        if (!line.empty())
            info += line + "\n";
    }
    std::string html = el.outerHTML().utf8().data();
    for (auto& ch : html) if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
    if (html.size() > 600) html = html.substr(0, 600) + " ...";
    info += "html: " + html + "\n";
    for (Element* e = &el; e; e = e->parentElement()) {
        std::string h = e->outerHTML().utf8().data();
        size_t gt = h.find('>');
        if (gt != std::string::npos) h = h.substr(0, gt + 1);
        if (h.size() > 700) h = h.substr(0, 700);
        std::string t = "inspect tag: " + h;
        sanpTrace(t.c_str());
        if (e->hasTagName(HTMLNames::aTag)) break;
    }
    pthread_mutex_lock(&g.lock);
    inspInfo = info;
    pthread_mutex_unlock(&g.lock);
}

static int magPct = 100, magX = 0, magY = 0;   // magnifier: the engine paints the page enlarged, so it stays sharp

void paintFrame()
{
    if (!cur->page)
        return;
    RefPtr frame = cur->page->localMainFrame();
    if (!frame || !frame->view())
        return;
    frame->view()->updateLayoutAndStyleIfNeededRecursive();
    pthread_mutex_lock(&g.lock);
    {
        cairo_t* cr = cairo_create(g.surface);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
        {
            IntPoint scroll = frame->view()->scrollPosition();
            int mp = magPct < 100 ? 100 : magPct;
            cairo_scale(cr, mp / 100.0, mp / 100.0);
            cairo_translate(cr, -magX, -magY);
            cairo_translate(cr, -scroll.x(), -scroll.y());
            GraphicsContextCairo context(cr);
            frame->view()->paintContents(context, IntRect(scroll.x() + magX, scroll.y() + magY, g.width * 100 / mp + 2, g.height * 100 / mp + 2));
            if (inspectOn) {
                cairo_translate(cr, scroll.x(), scroll.y());
                paintInspectOverlay(cr);
            }
        }
        cairo_destroy(cr);
        cairo_surface_flush(g.surface);
        g.hasFrame = true;
    }
    pthread_mutex_unlock(&g.lock);
    if (g.callback)
        g.callback(g.callbackArg);
}

// While the page is active (just loaded, scrolled, scripts running) the frame is repainted a few times a second.
static int dbgCount = 0;
void debugDump()
{
    RefPtr frame = cur->page->localMainFrame();
    if (!frame || !frame->document())
        return;
    auto* doc = frame->document();
    std::string s = "DBG readyState=" + std::to_string(static_cast<int>(doc->readyState())) + " loading=" + std::to_string(frame->loader().isLoading()) + " body=";
    if (doc->body())
        s += std::string(doc->body()->textContent().left(120).utf8().data());
    sanpTrace(s.c_str());
}

void tick()
{
    if (cur->state == 1 && (++dbgCount % 20) == 0)
        debugDump();
    if (cur->state == 1 && g.busyTicks < 5)
        g.busyTicks = 5;
    // Nothing else drives the page's rendering updates here: requestAnimationFrame callbacks, IntersectionObserver
    // (lazy images!), ResizeObserver, animations and transitions only run when the page is told to update.
    if (cur && cur->page) {
        cur->page->updateRendering();
        cur->page->finalizeRenderingUpdate({ });
    }
    if (g.busyTicks > 0) {
        --g.busyTicks;
        paintFrame();
    }
    RunLoop::mainSingleton().dispatchAfter(Seconds(0.1), [] { tick(); });
}

Tab* createTab()
{
    Tab* t = new Tab;
    creatingTab = t;
    TestPageOptions options;
    options.viewportSize = IntSize(g.width, g.height);
    options.makeBackForward = [] { return Ref<BackForwardClient> { adoptRef(*new SanpBackForwardList) }; };
    options.makeCookieJar = [] { return CookieJar::create(adoptRef(*new SanpStorageSessionProvider)); };
    options.configureSettings = [](Settings& settings) { settings.setScriptEnabled(true); settings.setLoadsImagesAutomatically(true); settings.setImagesEnabled(true); };
    options.makeFrameClient = [](LocalFrame& frame, FrameLoader& loader) -> UniqueRef<LocalFrameLoaderClient> { return makeUniqueRefWithoutRefCountedCheck<SanpFrameClient>(frame, loader, creatingTab); };
    t->page = createTestPage(options);
    creatingTab = nullptr;
    // The page configuration of the test page starts the main frame fully sandboxed; a browser's main frame is not.
    t->page->localMainFrame()->updateSandboxFlags({ }, Frame::NotifyUIProcess::No);
    // Meridien draws its own chrome; the page gets the whole width (no WebKit scrollbar column).
    t->page->localMainFrame()->view()->setCanHaveScrollbars(false);
    if (zoomFactor != 1.0f)
        t->page->localMainFrame()->setPageZoomFactor(zoomFactor);
    if (darkMode >= 0)
        t->page->setUseColorAppearance(darkMode == 1, false);
    pthread_mutex_lock(&g.lock);
    tabs.push_back(t);
    pthread_mutex_unlock(&g.lock);
    return t;
}

static double scrollPendX = 0, scrollPendY = 0, scrollFracX = 0, scrollFracY = 0;

// Makes t the shown tab: only that page is active and focused.
void selectTab(Tab* t)
{
    for (Tab* o : tabs) {
        bool on = o == t;
        o->page->focusController().setActive(on);
        o->page->focusController().setFocused(on);
        if (on)
            o->page->focusController().setFocusedFrame(o->page->localMainFrame());
    }
    pthread_mutex_lock(&g.lock);
    cur = t;
    pthread_mutex_unlock(&g.lock);
    scrollPendX = scrollPendY = scrollFracX = scrollFracY = 0;
    g.busyTicks = 40;
    paintFrame();
}

void* engineMain(void*)
{
    sanpTrace("engine thread start");
    {
        FcConfig* fontConfig = FcConfigCreate();
        FcConfigAppFontAddDir(fontConfig, reinterpret_cast<const FcChar8*>("PROGDIR:fonts"));
        FcConfigSetCurrent(fontConfig);
    }
    JSC::initialize();
    WTF::initializeMainThread();
    setPlatformStrategies(new SanpPlatformStrategies);

    selectTab(createTab());
    sanpTrace("engine page created");

    pthread_mutex_lock(&g.readyLock);
    g.ready = true;
    pthread_cond_signal(&g.readyCond);
    pthread_mutex_unlock(&g.readyLock);

    RunLoop::mainSingleton().dispatchAfter(Seconds(0.1), [] { tick(); });
    sanpTrace("engine run loop");
    RunLoop::run();
    // Like a worker thread, release this thread's WebCore data explicitly while the thread is still fully alive:
    // leaving it to the thread-exit destructor makes the font cache look itself up again mid-destruction and abort.
    WebCore::threadGlobalDataSingleton().destroy();
    return nullptr;
}

}

// Shuts the engine down in an orderly way before the program exits: the page loads are stopped, the engine thread
// leaves its run loop and is joined, and the network thread is stopped. (Leaving them running while the process
// tears down makes them touch freed memory.)
extern "C" void mrd_engine_stop(void)
{
    pthread_mutex_lock(&g.lock);
    g.callback = nullptr;
    pthread_mutex_unlock(&g.lock);
    RunLoop::mainSingleton().dispatch([] {
        for (Tab* t : tabs) {
            if (t->page) {
                if (RefPtr frame = t->page->localMainFrame())
                    frame->loader().stopAllLoaders();
            }
        }
        RunLoop::mainSingleton().stop();
    });
    pthread_join(g.thread, nullptr);
    CurlContext::singleton().scheduler().shutdown();
}

extern "C" int mrd_engine_start(int width, int height, MrdFrameCallback callback, void* callbackArg)
{
    g.width = width;
    g.height = height;
    g.callback = callback;
    g.callbackArg = callbackArg;
    g.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    pthread_mutex_init(&g.lock, nullptr);
    pthread_mutex_init(&g.readyLock, nullptr);
    pthread_cond_init(&g.readyCond, nullptr);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);
    if (pthread_create(&g.thread, &attr, engineMain, nullptr))
        return -1;
    pthread_mutex_lock(&g.readyLock);
    while (!g.ready)
        pthread_cond_wait(&g.readyCond, &g.readyLock);
    pthread_mutex_unlock(&g.readyLock);
    return 0;
}

static void loadNow(const std::string& html)
{
    RefPtr frame = cur->page->localMainFrame();
    loadHTMLIntoTestPage(*frame, String::fromUTF8(html.c_str()));
    g.busyTicks = 40;
    paintFrame();
}

extern "C" void mrd_engine_load_html(const char* utf8Html)
{
    std::string html(utf8Html);
    RunLoop::mainSingleton().dispatch([html] { loadNow(html); });
}

static void navigateNow(const std::string& url)
{
    RefPtr frame = cur->page->localMainFrame();
    pthread_mutex_lock(&g.lock);
    cur->state = 1;
    cur->url = url;
    cur->title.clear();
    cur->error.clear();
    pthread_mutex_unlock(&g.lock);
    g.busyTicks = 40;
    sanpTrace("navigateNow: load");
    frame->loader().load(FrameLoadRequest(*frame, ResourceRequest(URL(String::fromUTF8(url.c_str())))));
    sanpTrace("navigateNow: load returned");
}

extern "C" void mrd_engine_load_url(const char* url)
{
    std::string u(url);
    pthread_mutex_lock(&g.lock);
    cur->state = 1; cur->url = u; cur->title.clear(); cur->error.clear();
    pthread_mutex_unlock(&g.lock);
    RunLoop::mainSingleton().dispatch([u] { navigateNow(u); });
}

extern "C" void mrd_engine_go(int direction)
{
    RunLoop::mainSingleton().dispatch([direction] {
        if (direction == 0)
            cur->page->localMainFrame()->loader().reload();
        else if (direction == 2)
            cur->page->localMainFrame()->loader().stopAllLoaders();
        else
            cur->page->backForward().goBackOrForward(direction);
        g.busyTicks = 40;
    });
}

// state: 0 idle, 1 loading, 2 failed. Strings are copied (UTF-8, zero terminated).
extern "C" int mrd_engine_status(char* url, int urlSize, char* title, int titleSize, char* error, int errorSize, int* canBack, int* canForward)
{
    pthread_mutex_lock(&g.lock);
    int state = cur->state;
    if (url && urlSize > 0) { strncpy(url, cur->url.c_str(), urlSize - 1); url[urlSize - 1] = 0; }
    if (title && titleSize > 0) { strncpy(title, cur->title.c_str(), titleSize - 1); title[titleSize - 1] = 0; }
    if (error && errorSize > 0) { strncpy(error, cur->error.c_str(), errorSize - 1); error[errorSize - 1] = 0; }
    if (canBack) *canBack = cur->canBack;
    if (canForward) *canForward = cur->canForward;
    pthread_mutex_unlock(&g.lock);
    return state;
}


// type: 0 move, 1 button down, 2 button up (left button). x, y in page pixels.
static void updateTextFocus();
static bool mouseIsDown = false;
static Position dragBase;      // where a drag selection started (single clicks only)
static int clickCountNow = 0, lastClickX = 0, lastClickY = 0;
static MonotonicTime lastClickTime;

extern "C" void mrd_engine_mouse(int type, int x, int y)
{
    RunLoop::mainSingleton().dispatch([type, x, y] {
        RefPtr frame = cur->page->localMainFrame();
        if (!frame)
            return;
        if (inspectOn) {
            if (type == 2)
                return;
            IntPoint scroll = frame->view()->scrollPosition();
            HitTestResult result(IntPoint(x + scroll.x(), y + scroll.y()));
            frame->document()->hitTest(OptionSet<HitTestRequest::Type> { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::DisallowUserAgentShadowContent }, result);
            RefPtr<Element> el = result.targetElement();
            if (type == 0)
                inspHover = el;
            else if (el) {
                inspSel = el;
                buildInspectInfo(*el);
            }
            g.busyTicks = 10;
            paintFrame();
            return;
        }
        DoublePoint position(x, y);
        auto eventType = type == 0 ? PlatformEvent::Type::MouseMoved : (type == 1 ? PlatformEvent::Type::MousePressed : PlatformEvent::Type::MouseReleased);
        if (type == 1) {
            // Double and triple clicks select a word or a line: count presses that are close in time and place.
            MonotonicTime now = MonotonicTime::now();
            bool near = std::abs(x - lastClickX) < 5 && std::abs(y - lastClickY) < 5 && (now - lastClickTime).seconds() < 0.6;
            clickCountNow = near ? clickCountNow + 1 : 1;
            lastClickX = x; lastClickY = y; lastClickTime = now;
            mouseIsDown = true;
        }
        int clicks = type == 0 ? 0 : clickCountNow;
        MouseButton button = (type == 0 && !mouseIsDown) ? MouseButton::None : MouseButton::Left;
        PlatformMouseEvent event(position, position, button, eventType, clicks, { }, MonotonicTime::now(), 0, SyntheticClickType::NoTap, MouseEventInputSource::UserDriven);
        if (type == 0) {
            frame->eventHandler().handleMouseMoveEvent(event);
            if (mouseIsDown && dragBase.isNotNull()) {
                // The platform event handler of this port does not extend the selection while the button is held; do it here.
                IntPoint scroll = frame->view()->scrollPosition();
                VisiblePosition extent = frame->visiblePositionForPoint(IntPoint(x + scroll.x(), y + scroll.y()));
                if (extent.isNotNull())
                    frame->selection().setSelection(VisibleSelection(dragBase, extent.deepEquivalent()));
            }
        }
        else if (type == 1) {
            frame->eventHandler().handleMousePressEvent(event);
            dragBase = clicks == 1 && frame->selection().selection().isCaret() ? frame->selection().selection().base() : Position();
        } else {
            mouseIsDown = false;
            dragBase = Position();
            frame->eventHandler().handleMouseReleaseEvent(event);
        }
        updateTextFocus();
        g.busyTicks = 20;
        if (type == 0 && mouseIsDown) {
            std::string d = "drag move " + std::to_string(x) + "," + std::to_string(y) + " pressed=" + (frame->eventHandler().mousePressed() ? "1" : "0") + " sel=" + (frame->selection().selection().isRange() ? "range" : frame->selection().selection().isCaret() ? "caret" : "none");
            sanpTrace(d.c_str());
        }
        if (type != 0) {
            std::string d = "mouse type=" + std::to_string(type) + " at " + std::to_string(x) + "," + std::to_string(y) + " focused=";
            if (auto* doc = frame->document(); doc && doc->focusedElement())
                d += doc->focusedElement()->nodeName().utf8().data();
            else
                d += "none";
            sanpTrace(d.c_str());
        }
    });
}

// Types text into the focused element of the page (utf8). A backspace is "\b".
extern "C" void mrd_engine_text(const char* utf8)
{
    std::string text(utf8);
    RunLoop::mainSingleton().dispatch([text] {
        RefPtr frame = cur->page->localMainFrame();
        if (!frame)
            return;
        sanpTrace("engine text");
        if (!frame->selection().selection().isCaretOrRange()) {
            // A click focused the field without leaving a caret in it; put one there so typing lands in the field.
            if (RefPtr doc = frame->document()) {
                if (RefPtr el = doc->focusedElement())
                    el->updateFocusAppearance(SelectionRestorationMode::PlaceCaretAtStart, SelectionRevealMode::DoNotReveal);
            }
        }
        if (text == "\b")
            frame->editor().command("DeleteBackward"_s).execute();
        else if (text == "\n")
            frame->editor().command("InsertNewline"_s).execute();
        else
            {
            bool handled = frame->editor().insertText(String::fromUTF8(text.c_str()), nullptr);
            if (!handled) {
                sanpTrace("insertText not handled, typing directly");
                if (RefPtr doc = frame->document())
                    TypingCommand::insertText(doc.releaseNonNull(), String::fromUTF8(text.c_str()), nullptr, { });
            }
        }
        {
            auto& sel = frame->selection();
            std::string d = std::string("after text: selType=") + std::string(sel.selection().isCaret() ? "caret" : sel.selection().isRange() ? "range" : "none") + " editable=" + (sel.selection().isContentEditable() ? "1" : "0") + " canEdit=" + (frame->editor().canEdit() ? "1" : "0");
            if (RefPtr doc = frame->document()) { if (RefPtr el = doc->focusedElement()) { d += " focus=" + std::string(el->localName().string().utf8().data()); if (auto* ta = dynamicDowncast<HTMLTextAreaElement>(el.get())) d += " value=[" + std::string(String(ta->value()).utf8().data()) + "] rect=" + std::to_string(ta->boundingBoxInRootViewCoordinates().width()) + "x" + std::to_string(ta->boundingBoxInRootViewCoordinates().height()); } }
            sanpTrace(d.c_str());
        }
        g.busyTicks = 20;
    });
}

static void updateTextFocus()
{
    int focus = 0;
    if (cur->page) {
        if (RefPtr frame = cur->page->localMainFrame()) {
            if (RefPtr doc = frame->document()) {
                if (RefPtr el = doc->focusedElement())
                    focus = (is<HTMLTextFormControlElement>(*el) || el->hasEditableStyle()) ? 1 : 0;
            }
        }
    }
    cur->textFocus = focus;
}

extern "C" int mrd_engine_text_focus(void) { return cur->textFocus; }
extern "C" int mrd_engine_error_kind(void) { return cur->errorKind; }

extern "C" void mrd_engine_key(int vk, const char* key, const char* ident, const char* ch)
{
    std::string k(key ? key : ""), id(ident ? ident : ""), c(ch ? ch : "");
    RunLoop::mainSingleton().dispatch([vk, k, id, c] {
        RefPtr frame = cur->page->localMainFrame();
        if (!frame)
            return;
        auto make = [&](PlatformEvent::Type type, const String& text) {
            return PlatformKeyboardEvent(type, text, text, String::fromUTF8(k.c_str()), String::fromUTF8(k.c_str()), String::fromUTF8(id.c_str()), vk, false, false, false, { }, MonotonicTime::now());
        };
        bool handled = frame->eventHandler().keyEvent(make(PlatformEvent::Type::RawKeyDown, String()));
        if (!handled && c.empty()) {
            // The page did not use the key and this port has no platform key bindings, so editing keys map to editor commands here.
            const char* cmd = nullptr;
            if (k == "Backspace") cmd = "DeleteBackward";
            else if (k == "Delete") cmd = "DeleteForward";
            else if (k == "ArrowLeft") cmd = "MoveLeft";
            else if (k == "ArrowRight") cmd = "MoveRight";
            else if (k == "ArrowUp") cmd = "MoveUp";
            else if (k == "ArrowDown") cmd = "MoveDown";
            if (cmd && frame->selection().selection().isContentEditable())
                frame->editor().command(String::fromUTF8(cmd)).execute();
        }
        if (!c.empty())
            frame->eventHandler().keyEvent(make(PlatformEvent::Type::Char, String::fromUTF8(c.c_str())));
        frame->eventHandler().keyEvent(make(PlatformEvent::Type::KeyUp, String()));
        updateTextFocus();
        g.busyTicks = 20;
    });
}

extern "C" void mrd_engine_set_dark(int dark)
{
    darkMode = dark ? 1 : 0;
    if (tabs.empty())
        return;
    RunLoop::mainSingleton().dispatch([] {
        for (Tab* t : tabs)
            t->page->setUseColorAppearance(darkMode == 1, false);
        g.busyTicks = 10;
    });
}

extern "C" void mrd_engine_zoom(int percent)
{
    RunLoop::mainSingleton().dispatch([percent] {
        zoomFactor = percent / 100.0f;
        for (Tab* t : tabs) {
            if (RefPtr frame = t->page->localMainFrame())
                frame->setPageZoomFactor(zoomFactor);
        }
        g.busyTicks = 10;
        paintFrame();
    });
}


// When the program aborts (a WebKit CRASH(), an uncaught exception, a failed allocation ...) write down where it happened,
// so that the cause can be found: the return addresses on the stack, as offsets from paintFrame().
extern "C" void abort(void)
{
    static int inAbort = 0;
    if (!inAbort) {
        inAbort = 1;
        char m[160];
        unsigned long base = (unsigned long)&paintFrame;
        snprintf(m, sizeof m, "ABORT: paintFrame at 0x%lx", base);
        sanpTrace(m);
        unsigned long* sp = (unsigned long*)__builtin_frame_address(0);
        int shown = 0;
        FILE* f = fopen("RAM:Meridien_abort.txt", "w");
        if (f)
            fprintf(f, "paintFrame 0x%lx\n", base);
        for (int i = 0; i < 24000 && shown < 120; i++) {
            unsigned long v = sp[i];
            if (v > base - 0x0e000000UL && v < base + 0x04000000UL && (v & 0x3) == (v & 0x3)) {
                snprintf(m, sizeof m, "ABORT: stack[%d] 0x%lx (paintFrame%+ld)", i, v, (long)(v - base));
                sanpTrace(m);
                if (f)
                    fprintf(f, "%lx %ld\n", v, (long)(v - base));
                shown++;
            }
        }
        if (f)
            fclose(f);
    }
    __builtin_trap();
}

extern "C" void mrd_engine_set_magnifier(int percent, int x, int y)
{
    RunLoop::mainSingleton().dispatch([percent, x, y] {
        magPct = percent; magX = x; magY = y;
        paintFrame();
    });
}

extern "C" void mrd_engine_lock(void) { pthread_mutex_lock(&g.lock); }
extern "C" void mrd_engine_unlock(void) { pthread_mutex_unlock(&g.lock); }

extern "C" void mrd_engine_resize(int width, int height)
{
    RunLoop::mainSingleton().dispatch([width, height] {
        pthread_mutex_lock(&g.lock);
        cairo_surface_destroy(g.surface);
        g.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
        g.width = width;
        g.height = height;
        pthread_mutex_unlock(&g.lock);
        for (Tab* t : tabs) {
            if (RefPtr frame = t->page->localMainFrame())
                frame->view()->resize(IntSize(width, height));
        }
        if (RefPtr frame = cur->page->localMainFrame()) {
            char m[160]; snprintf(m, sizeof(m), "resize %dx%d view=%dx%d visible=%dx%d contents=%dx%d", width, height, frame->view()->width(), frame->view()->height(), frame->view()->visibleWidth(), frame->view()->visibleHeight(), frame->view()->contentsWidth(), frame->view()->contentsHeight());
            sanpTrace(m);
        }
        g.busyTicks = 10;
        paintFrame();
    });
}

// Smooth scrolling: requests add to a pending distance that is eased out over a short time (about 0.2 s).
static bool scrollAnimating = false;
static MonotonicTime scrollLast;

static void scrollStep()
{
    RefPtr frame = cur->page->localMainFrame();
    if (!frame || !frame->view()) {
        scrollAnimating = false;
        return;
    }
    auto now = MonotonicTime::now();
    double dt = (now - scrollLast).seconds();
    scrollLast = now;
    if (dt > 0.1)
        dt = 0.1;
    double f = 1.0 - exp(-dt / 0.07);
    double sx = scrollPendX * f, sy = scrollPendY * f;
    scrollPendX -= sx;
    scrollPendY -= sy;
    scrollFracX += sx;
    scrollFracY += sy;
    bool last = (fabs(scrollPendX) + fabs(scrollPendY)) < 1.0;
    if (last) {
        scrollFracX += scrollPendX;
        scrollFracY += scrollPendY;
        scrollPendX = scrollPendY = 0;
    }
    int ix = static_cast<int>(lround(scrollFracX)), iy = static_cast<int>(lround(scrollFracY));
    scrollFracX -= ix;
    scrollFracY -= iy;
    IntPoint before = frame->view()->scrollPosition();
    if (ix || iy)
        frame->view()->scrollBy(IntSize(ix, iy));
    IntPoint after = frame->view()->scrollPosition();
    if ((ix || iy) && before == after) {                 // hit the top or bottom: nothing more to scroll
        scrollPendX = scrollPendY = scrollFracX = scrollFracY = 0;
        last = true;
    }
    g.busyTicks = 10;
    paintFrame();
    if (last) {
        scrollAnimating = false;
        return;
    }
    RunLoop::mainSingleton().dispatchAfter(Seconds(0.016), [] { scrollStep(); });
}

extern "C" void mrd_engine_scroll(int dx, int dy)
{
    RunLoop::mainSingleton().dispatch([dx, dy] {
        if (!cur->page || !cur->page->localMainFrame())
            return;
        scrollPendX += dx;
        scrollPendY += dy;
        if (!scrollAnimating) {
            scrollAnimating = true;
            scrollLast = MonotonicTime::now();
            scrollStep();
        }
    });
}

extern "C" int mrd_engine_copy_frame(unsigned char* dst, int dstStride, int dstWidth, int dstHeight)
{
    pthread_mutex_lock(&g.lock);
    int copied = 0;
    if (g.hasFrame) {
        const unsigned char* src = cairo_image_surface_get_data(g.surface);
        int srcStride = cairo_image_surface_get_stride(g.surface);
        int w = dstWidth < g.width ? dstWidth : g.width;
        int h = dstHeight < g.height ? dstHeight : g.height;
        for (int y = 0; y < h; ++y)
            memcpy(dst + y * dstStride, src + y * srcStride, w * 4);
        copied = 1;
    }
    pthread_mutex_unlock(&g.lock);
    return copied;
}


// ---- tabs ------------------------------------------------------------------------------------------------------
// The tab operations wait until the engine thread has done them, so the interface and the engine always agree on the
// tab list.
static void runSync(Function<void()>&& work)
{
    struct Wait { pthread_mutex_t m; pthread_cond_t c; bool done; } w;
    pthread_mutex_init(&w.m, nullptr);
    pthread_cond_init(&w.c, nullptr);
    w.done = false;
    RunLoop::mainSingleton().dispatch([&w, work = WTF::move(work)]() mutable {
        work();
        pthread_mutex_lock(&w.m);
        w.done = true;
        pthread_cond_signal(&w.c);
        pthread_mutex_unlock(&w.m);
    });
    pthread_mutex_lock(&w.m);
    while (!w.done)
        pthread_cond_wait(&w.c, &w.m);
    pthread_mutex_unlock(&w.m);
    pthread_mutex_destroy(&w.m);
    pthread_cond_destroy(&w.c);
}

extern "C" int mrd_engine_tab_count(void)
{
    pthread_mutex_lock(&g.lock);
    int n = static_cast<int>(tabs.size());
    pthread_mutex_unlock(&g.lock);
    return n;
}

extern "C" int mrd_engine_tab_active(void)
{
    pthread_mutex_lock(&g.lock);
    int at = 0;
    for (size_t i = 0; i < tabs.size(); ++i) {
        if (tabs[i] == cur)
            at = static_cast<int>(i);
    }
    pthread_mutex_unlock(&g.lock);
    return at;
}

// Opens a new empty tab after the last one and shows it. Returns its index.
extern "C" int mrd_engine_tab_new(void)
{
    runSync([] { selectTab(createTab()); });
    return mrd_engine_tab_count() - 1;
}

extern "C" void mrd_engine_tab_select(int index)
{
    runSync([index] {
        if (index >= 0 && index < static_cast<int>(tabs.size()) && tabs[index] != cur)
            selectTab(tabs[index]);
    });
}

// Closes a tab (never the last one). The shown tab afterwards is the neighbour of a closed shown tab, or the same
// tab as before. Returns the index of the shown tab.
extern "C" int mrd_engine_tab_close(int index)
{
    runSync([index] {
        if (tabs.size() < 2 || index < 0 || index >= static_cast<int>(tabs.size()))
            return;
        Tab* victim = tabs[index];
        Tab* show = cur;
        if (victim == cur)
            show = tabs[index + 1 < static_cast<int>(tabs.size()) ? index + 1 : index - 1];
        if (RefPtr frame = victim->page->localMainFrame())
            frame->loader().stopAllLoaders();
        pthread_mutex_lock(&g.lock);
        tabs.erase(tabs.begin() + index);
        pthread_mutex_unlock(&g.lock);
        if (victim == cur) {
            cur = nullptr;
            selectTab(show);
        }
        victim->page = nullptr;
        delete victim;
    });
    return mrd_engine_tab_active();
}

// State of any tab (not only the shown one). Returns 0 idle, 1 loading, 2 failed, -1 no such tab.
extern "C" int mrd_engine_tab_icon(int index, unsigned char* bgra)
{
    int ok = 0;
    pthread_mutex_lock(&g.lock);
    if (index >= 0 && index < static_cast<int>(tabs.size()) && tabs[index]->icon.size() == 1024) {
        memcpy(bgra, tabs[index]->icon.data(), 1024);
        ok = 1;
    }
    pthread_mutex_unlock(&g.lock);
    return ok;
}

// Moves a tab to a new place in the strip; returns the index of the shown tab afterwards.
extern "C" int mrd_engine_tab_move(int from, int to)
{
    pthread_mutex_lock(&g.lock);
    int n = static_cast<int>(tabs.size());
    if (from >= 0 && from < n && to >= 0 && to < n && from != to) {
        Tab* t = tabs[from];
        tabs.erase(tabs.begin() + from);
        tabs.insert(tabs.begin() + to, t);
    }
    pthread_mutex_unlock(&g.lock);
    return mrd_engine_tab_active();
}

extern "C" int mrd_engine_tab_info(int index, char* title, int titleSize, char* url, int urlSize)
{
    pthread_mutex_lock(&g.lock);
    int state = -1;
    if (index >= 0 && index < static_cast<int>(tabs.size())) {
        Tab* t = tabs[index];
        state = t->state;
        if (title && titleSize > 0) { strncpy(title, t->title.c_str(), titleSize - 1); title[titleSize - 1] = 0; }
        if (url && urlSize > 0) { strncpy(url, t->url.c_str(), urlSize - 1); url[urlSize - 1] = 0; }
    }
    pthread_mutex_unlock(&g.lock);
    return state;
}


// ---- downloads: state for the interface ----------------------------------------------------------------------------
extern "C" int mrd_engine_download_status(char* name, int nameSize, int* percent)
{
    pthread_mutex_lock(&g.lock);
    int state = dl.state;
    if (name && nameSize > 0) { strncpy(name, dl.name.c_str(), nameSize - 1); name[nameSize - 1] = 0; }
    if (percent)
        *percent = dl.total > 0 ? static_cast<int>(dl.got * 100 / dl.total) : -1;
    pthread_mutex_unlock(&g.lock);
    return state;
}

extern "C" int mrd_engine_download_anim(void)
{
    pthread_mutex_lock(&g.lock);
    long long t = dl.startedMs < 0 ? -1 : nowMs() - dl.startedMs;
    pthread_mutex_unlock(&g.lock);
    return (t < 0 || t > 2650) ? -1 : static_cast<int>(t);
}

extern "C" int mrd_engine_pending_tab(char* url, int len)
{
    int r = 0;
    pthread_mutex_lock(&pendingNewTabMutex);
    if (!pendingNewTabUrl.empty()) {
        snprintf(url, len, "%s", pendingNewTabUrl.c_str());
        pendingNewTabUrl.clear();
        r = 1;
    }
    pthread_mutex_unlock(&pendingNewTabMutex);
    return r;
}

extern "C" int mrd_engine_download_count(void)
{
    pthread_mutex_lock(&g.lock);
    int n = static_cast<int>(dlItems.size());
    pthread_mutex_unlock(&g.lock);
    return n;
}

extern "C" int mrd_engine_download_item(int index, char* name, int nameSize, long long* got, long long* total)
{
    int state = 0;
    pthread_mutex_lock(&g.lock);
    if (index >= 0 && index < static_cast<int>(dlItems.size())) {
        const DlItem& it = dlItems[index];
        if (name && nameSize > 0) { strncpy(name, it.name.c_str(), nameSize - 1); name[nameSize - 1] = 0; }
        if (got) *got = it.got;
        if (total) *total = it.total;
        state = it.state;
    }
    pthread_mutex_unlock(&g.lock);
    return state;
}

extern "C" void mrd_engine_inspect_set(int on)
{
    RunLoop::mainSingleton().dispatch([on] {
        inspectOn = on != 0;
        inspHover = nullptr;
        inspSel = nullptr;
        pthread_mutex_lock(&g.lock);
        inspInfo.clear();
        pthread_mutex_unlock(&g.lock);
        g.busyTicks = 10;
        paintFrame();
    });
}

extern "C" int mrd_engine_inspect_info(char* buf, int len)
{
    pthread_mutex_lock(&g.lock);
    snprintf(buf, len, "%s", inspInfo.c_str());
    int n = static_cast<int>(inspInfo.size());
    pthread_mutex_unlock(&g.lock);
    return n;
}
