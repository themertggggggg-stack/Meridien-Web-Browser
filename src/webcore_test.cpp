#include "config.h"
// SanpOS WebCore smoke test: headless page -> layout -> paint to a Cairo bitmap.
#include <WebCore/BlobRegistry.h>
#include <WebCore/Color.h>
#include <WebCore/Document.h>
#include <WebCore/Element.h>
#include <WebCore/GraphicsContextCairo.h>
#include <WebCore/IntRect.h>
#include <WebCore/LoaderStrategy.h>
#include <WebCore/LocalFrame.h>
#include <fontconfig/fontconfig.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/DocumentWriter.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/DocumentView.h>
#include <WebCore/Pasteboard.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/MediaStrategy.h>
#include <WebCore/Page.h>
#include <WebCore/PasteboardItemInfo.h>
#include <WebCore/PasteboardStrategy.h>
#include <WebCore/PlatformStrategies.h>
#include <WebCore/ResourceError.h>
#include <WebCore/SharedBuffer.h>
#include "TestPage.h"
#include <JavaScriptCore/InitializeThreading.h>
#include <cairo.h>
#include <stdio.h>
#include <wtf/MainThread.h>
#include <wtf/URL.h>
#include <wtf/text/WTFString.h>

using namespace WebCore;

namespace {

class SanpLoaderStrategy final : public LoaderStrategy {
public:
    void loadResource(LocalFrame&, CachedResource&, ResourceRequest&&, const ResourceLoaderOptions&, CompletionHandler<void(RefPtr<SubresourceLoader>&&)>&&) final { }
    void loadResourceSynchronously(FrameLoader&, ResourceLoaderIdentifier, const ResourceRequest&, ClientCredentialPolicy, const FetchOptions&, const HTTPHeaderMap&, ResourceError&, ResourceResponse&, Vector<uint8_t>&) final { }
    void pageLoadCompleted(Page&) final { }
    void browsingContextRemoved(LocalFrame&) final { }
    void remove(ResourceLoader*) final { }
    void setDefersLoading(ResourceLoader&, bool) final { }
    void crossOriginRedirectReceived(ResourceLoader*, const URL&) final { }
    void servePendingRequests(ResourceLoadPriority) final { }
    void suspendPendingRequests() final { }
    void resumePendingRequests() final { }
    void startPingLoad(LocalFrame&, ResourceRequest&, const HTTPHeaderMap&, const FetchOptions&, ContentSecurityPolicyImposition, PingLoadCompletionHandler&&) final { }
    void preconnectTo(FrameLoader&, ResourceRequest&&, StoredCredentialsPolicy, ShouldPreconnectAsFirstParty, PreconnectCompletionHandler&&) final { }
    void setCaptureExtraNetworkLoadMetricsEnabled(bool) final { }
    bool isOnLine() const final { return true; }
    void addOnlineStateChangeListener(Function<void(bool)>&&) final { }
    void isResourceLoadFinished(CachedResource&, CompletionHandler<void(bool)>&&) final { }
    ResourceError cancelledError(const ResourceRequest&) const final { return { }; }
    ResourceError blockedError(const ResourceRequest&) const final { return { }; }
    bool isBlockedError(const ResourceError&) const final { return false; }
    ResourceError blockedByContentBlockerError(const ResourceRequest&) const final { return { }; }
    ResourceError cannotShowURLError(const ResourceRequest&) const final { return { }; }
    ResourceError interruptedForPolicyChangeError(const ResourceRequest&) const final { return { }; }
    ResourceError cannotShowMIMETypeError(const ResourceResponse&) const final { return { }; }
    ResourceError fileDoesNotExistError(const ResourceResponse&) const final { return { }; }
    ResourceError httpsUpgradeRedirectLoopError(const ResourceRequest&) const final { return { }; }
    ResourceError httpNavigationWithHTTPSOnlyError(const ResourceRequest&) const final { return { }; }
    bool isHttpNavigationWithHTTPSOnlyError(const ResourceError&) const final { return false; }
    ResourceError pluginWillHandleLoadError(const ResourceResponse&) const final { return { }; }
};

class SanpPasteboardStrategy final : public PasteboardStrategy {
public:
    void getTypes(Vector<String>&) final { }
    void writeToPasteboard(const PasteboardWebContent&) final { }
    void writeToPasteboard(const String&, const String&) final { }
    String readStringFromPasteboard(size_t, const String&, const String&, const PasteboardContext*) final { return { }; }
    RefPtr<SharedBuffer> readBufferFromPasteboard(std::optional<size_t>, const String&, const String&, const PasteboardContext*) final { return nullptr; }
    URL readURLFromPasteboard(size_t, const String&, String&, const PasteboardContext*) final { return { }; }
    std::optional<PasteboardItemInfo> informationForItemAtIndex(size_t, const String&, int64_t, const PasteboardContext*) final { return std::nullopt; }
    std::optional<Vector<PasteboardItemInfo>> allPasteboardItemInfo(const String&, int64_t, const PasteboardContext*) final { return std::nullopt; }
    int getPasteboardItemsCount(const String&, const PasteboardContext*) final { return 0; }
    Vector<String> typesSafeForDOMToReadAndWrite(const String&, const String&, const PasteboardContext*) final { return { }; }
    int64_t writeCustomData(const Vector<PasteboardCustomData>&, const String&, const PasteboardContext*) final { return 0; }
    bool containsStringSafeForDOMToReadForType(const String&, const String&, const PasteboardContext*) final { return false; }
};

class SanpBlobRegistry final : public BlobRegistry {
public:
    void registerInternalFileBlobURL(const URL&, Ref<BlobDataFileReference>&&, const String&, const String&) final { }
    void registerInternalBlobURL(const URL&, Vector<BlobPart>&&, const String&) final { }
    void registerBlobURL(const URL&, const URL&, const PolicyContainer&, const std::optional<SecurityOriginData>&) final { }
    void registerInternalBlobURLOptionallyFileBacked(const URL&, const URL&, RefPtr<BlobDataFileReference>&&, const String&) final { }
    void registerInternalBlobURLForSlice(const URL&, const URL&, long long, long long, const String&) final { }
    void unregisterBlobURL(const URL&, const std::optional<SecurityOriginData>&) final { }
    void registerBlobURLHandle(const URL&, const std::optional<SecurityOriginData>&) final { }
    void unregisterBlobURLHandle(const URL&, const std::optional<SecurityOriginData>&) final { }
    String blobType(const URL&) final { return emptyString(); }
    unsigned long long blobSize(const URL&) final { return 0; }
    void writeBlobsToTemporaryFilesForIndexedDB(const Vector<String>&, CompletionHandler<void(Vector<String>&&)>&&) final { }
};

class SanpMediaStrategy final : public MediaStrategy { };

class SanpPlatformStrategies final : public PlatformStrategies {
private:
    LoaderStrategy* createLoaderStrategy() final { return new SanpLoaderStrategy; }
    PasteboardStrategy* createPasteboardStrategy() final { return new SanpPasteboardStrategy; }
    MediaStrategy* createMediaStrategy() final { return new SanpMediaStrategy; }
    BlobRegistry* createBlobRegistry() final { return new SanpBlobRegistry; }
};

}

extern "C" void sanpTrace(const char*);
int webRealMain(int, char**)
{
    sanpTrace("webRealMain");
    printf("WEBCORE-TEST start\n"); fflush(stdout);
    // The browser ships its own font drawer: fontconfig gets a configuration that holds only that drawer, so no
    // system-wide font scan (or configuration file lookup) happens at start-up.
    {
        FcConfig* fontConfig = FcConfigCreate();
        FcBool added = FcConfigAppFontAddDir(fontConfig, reinterpret_cast<const FcChar8*>("PROGDIR:fonts"));
        FcConfigSetCurrent(fontConfig);
        printf("WEBCORE-TEST fonts added=%d\n", (int)added); fflush(stdout);
        sanpTrace(added ? "app font drawer added" : "app font drawer FAILED");
    }
    sanpTrace("JSC::initialize");
    JSC::initialize();
    sanpTrace("initializeMainThread");
    WTF::initializeMainThread();
    setPlatformStrategies(new SanpPlatformStrategies);
    printf("WEBCORE-TEST runtime initialised\n"); fflush(stdout);

    const int width = 400, height = 200;
    TestPageOptions options;
    options.viewportSize = IntSize(width, height);
    sanpTrace("createTestPage");
    Ref<Page> page = createTestPage(options);
    sanpTrace("page created");
    printf("WEBCORE-TEST page created\n"); fflush(stdout);
    sanpTrace("loadHTML");

    RefPtr<LocalFrame> frame = page->localMainFrame();
    {
        String html = "<!DOCTYPE html><html><body style='margin:0;background:#ffffff'><div id='box' style='width:100px;height:50px;background:#ff0000'></div><div id='t' style='font:20px sans-serif;color:#000000'>Hello SanpOS</div></body></html>"_s;
        RefPtr activeDocumentLoader = frame->loader().activeDocumentLoader();
        sanpTrace("have document loader");
        auto& writer = activeDocumentLoader->writer();
        writer.setMIMEType("text/html"_s);
        sanpTrace("writer.begin");
        writer.begin();
        sanpTrace("writer.insertDataSynchronously");
        writer.insertDataSynchronously(html);
        sanpTrace("writer.end");
        writer.end();
        sanpTrace("updateLayout");
        if (RefPtr document = frame->document())
            document->updateLayoutIgnorePendingStylesheets();
        sanpTrace("layout done");
    }
    printf("WEBCORE-TEST html loaded\n"); fflush(stdout);
    sanpTrace("html loaded");

    sanpTrace("get document");
    RefPtr document = frame->document();
    if (auto box = document->getElementById(AtomString("box"_s))) {
        sanpTrace("boundingClientRect");
        auto rect = box->boundingClientRect();
        sanpTrace("have rect");
        printf("WEBCORE-TEST box %d x %d\n", (int)rect.width(), (int)rect.height());
    } else
        printf("WEBCORE-TEST box missing\n");
    fflush(stdout);

    sanpTrace("create cairo surface");
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    {
        char msg[160];
        snprintf(msg, sizeof(msg), "surface status=%d (%s) data=%p stride=%d", (int)cairo_surface_status(surface), cairo_status_to_string(cairo_surface_status(surface)), (void*)cairo_image_surface_get_data(surface), cairo_image_surface_get_stride(surface));
        sanpTrace(msg);
    }
    cairo_t* cr = cairo_create(surface);
    {
        char msg[120]; snprintf(msg, sizeof(msg), "cairo_t status=%d (%s)", (int)cairo_status(cr), cairo_status_to_string(cairo_status(cr))); sanpTrace(msg);
    }
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    {
        sanpTrace("GraphicsContextCairo");
        GraphicsContextCairo context(cr);
        sanpTrace("updateLayoutAndStyle");
        frame->view()->updateLayoutAndStyleIfNeededRecursive();
        sanpTrace("paintContents");
        frame->view()->paintContents(context, IntRect(0, 0, width, height));
        sanpTrace("painted");
    }
    cairo_surface_flush(surface);
    {
        char msg[120]; snprintf(msg, sizeof(msg), "after paint: cairo_t status=%d (%s)", (int)cairo_status(cr), cairo_status_to_string(cairo_status(cr))); sanpTrace(msg);
    }
    const unsigned char* data = cairo_image_surface_get_data(surface);
    int stride = cairo_image_surface_get_stride(surface);
    int red = 0, dark = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const unsigned char* p = data + y * stride + x * 4; // B G R A
            if (p[2] > 200 && p[1] < 60 && p[0] < 60)
                ++red;
            else if (p[2] < 100 && p[1] < 100 && p[0] < 100)
                ++dark;
        }
    }
    {
        char msg[120]; snprintf(msg, sizeof(msg), "PIXELS red=%d dark=%d", red, dark); sanpTrace(msg);
    }
    printf("WEBCORE-TEST pixels red=%d dark=%d (expect red=5000, dark>0 when text renders)\n", red, dark);
    cairo_surface_write_to_png(surface, "RAM:webcore_test.png");
    printf("WEBCORE-TEST done\n");
    fflush(stdout);
    return 0;
}
