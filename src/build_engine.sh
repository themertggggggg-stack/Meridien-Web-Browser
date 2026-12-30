B=~/webkit-port/sanp-build; S=~/webkit-port/sysroot
FL=$B/Source/WebCore/CMakeFiles/WebCore.dir/flags.make
DEFS=$(grep '^CXX_DEFINES' $FL | sed 's/^CXX_DEFINES = //;s/-DBUILDING_WebCore//;s/-DSTATICALLY_LINKED_WITH_[A-Za-z]*//g')
INCS=$(grep '^CXX_INCLUDES' $FL | sed 's/^CXX_INCLUDES = //')
FLAGS=$(grep '^CXX_FLAGS' $FL | sed 's/^CXX_FLAGS = //;s/-Wextra//;s/-Wall//')
CXX=~/meridian/bin13/x86_64-aros-g++
M="/mnt/c/Source Codes/mrd"
cd ~/webkit-port/embed
cp "$M"/meridien_engine.h "$M"/ui_entry.cpp "$M"/meridien_ui.c "$M"/crab_png.h "$M"/errart_png.h "$M"/nazlogo_black_png.h "$M"/nazlogo_white_png.h "$M"/sanplogo_black_png.h "$M"/sanplogo_white_png.h .
awk '/^extern "C" void sanpTrace/ && !d {d=1} !d' webcore_test.cpp > meridien_engine.cpp
cat "$M"/engine_tail.cpp >> meridien_engine.cpp
LS=$HOME/webkit-new/Source/WebKitLegacy/WebCoreSupport
sed 's/WebResourceLoadScheduler/SanpLoadScheduler/g;s/webResourceLoadScheduler/sanpLoadScheduler/g' $LS/WebResourceLoadScheduler.h > SanpLoadScheduler.h
sed 's/WebResourceLoadScheduler/SanpLoadScheduler/g;s/webResourceLoadScheduler/sanpLoadScheduler/g;s#"WebResourceLoadScheduler.h"#"SanpLoadScheduler.h"#' $LS/WebResourceLoadScheduler.cpp > SanpLoadScheduler.cpp

cat >> SanpLoadScheduler.cpp <<'CPP'

// Error factories (the Cocoa build gets these from NSError based code)
static ResourceError sanpError(int code, const URL& url, const char* text)
{
    return ResourceError { "SanpOS"_s, code, url, String::fromUTF8(text), ResourceError::Type::General };
}
ResourceError SanpLoadScheduler::cancelledError(const ResourceRequest& r) const { return ResourceError { "SanpOS"_s, 1, r.url(), "Cancelled"_s, ResourceError::Type::Cancellation }; }
ResourceError SanpLoadScheduler::blockedError(const ResourceRequest& r) const { return sanpError(2, r.url(), "Blocked"); }
bool SanpLoadScheduler::isBlockedError(const ResourceError& e) const { return e.domain() == "SanpOS"_s && e.errorCode() == 2; }
ResourceError SanpLoadScheduler::blockedByContentBlockerError(const ResourceRequest& r) const { return sanpError(3, r.url(), "Blocked by the shield"); }
ResourceError SanpLoadScheduler::cannotShowURLError(const ResourceRequest& r) const { return sanpError(4, r.url(), "Cannot show this address"); }
ResourceError SanpLoadScheduler::interruptedForPolicyChangeError(const ResourceRequest& r) const { return sanpError(5, r.url(), "Interrupted"); }
ResourceError SanpLoadScheduler::cannotShowMIMETypeError(const ResourceResponse& r) const { return sanpError(6, r.url(), "Cannot show this kind of content"); }
ResourceError SanpLoadScheduler::fileDoesNotExistError(const ResourceResponse& r) const { return sanpError(7, r.url(), "File does not exist"); }
ResourceError SanpLoadScheduler::httpsUpgradeRedirectLoopError(const ResourceRequest& r) const { return sanpError(8, r.url(), "Redirect loop"); }
ResourceError SanpLoadScheduler::httpNavigationWithHTTPSOnlyError(const ResourceRequest& r) const { return sanpError(9, r.url(), "HTTPS only"); }
bool SanpLoadScheduler::isHttpNavigationWithHTTPSOnlyError(const ResourceError& e) const { return e.domain() == "SanpOS"_s && e.errorCode() == 9; }
ResourceError SanpLoadScheduler::pluginWillHandleLoadError(const ResourceResponse& r) const { return sanpError(10, r.url(), "Plug-in"); }
CPP
python3 - <<'PY'
import re
p='SanpLoadScheduler.cpp'
s=open(p).read()
if 'extern "C" void sanpTrace' not in s:
    s=s.replace('using namespace WebCore;','using namespace WebCore;\nextern "C" void sanpTrace(const char*);',1)
    s=re.sub(r'(\n[A-Za-z_:<>& ]*?SanpLoadScheduler::(\w+)\([^\n]*\)[^\n]*\n\{\n)', lambda m: m.group(1)+'    sanpTrace("SLS::'+m.group(2)+'");\n', s)
    open(p,'w').write(s)
PY
sed -i 's/^class SanpMediaStrategy final : public MediaStrategy { };/class SanpMediaStrategy final : public MediaStrategy { Ref<AudioDestination> createAudioDestination(const AudioDestinationCreationOptions\& o) final { return AudioDestination::create(o); } };/;s#^\#include "TestPage.h"#\#include "TestPage.h"\n\#include <WebCore\/AudioDestination.h>#' meridien_engine.cpp
cp "$M"/sanp_audio.cpp "$M"/sanp_stubs.cpp "$M"/sanp_idb.cpp "$M"/TestPage.cpp .
cp $HOME/webkit-new/Source/WebKitLegacy/Storage/InProcessIDBServer.cpp $HOME/webkit-new/Source/WebKitLegacy/Storage/InProcessIDBServer.h .
sed -i '1i #include "config.h"' InProcessIDBServer.cpp
sed -i 's/return new SanpLoaderStrategy;/return new SanpLoadScheduler;/;s/^#include "TestPage.h"/#include "TestPage.h"\n#include "SanpLoadScheduler.h"/' meridien_engine.cpp
python3 - <<'PY'
import re
p='SanpLoadScheduler.cpp'
s=open(p).read()
s=s.replace('#include "SanpLoadScheduler.h"','#include "config.h"\n#include "SanpLoadScheduler.h"',1)
s=s.replace('#include "PingHandle.h"\n','#include <WebCore/ResourceHandle.h>\n#include <WebCore/ResourceResponse.h>\n')
s=s.replace('PingHandle::start(frame.loader().networkingContext(), request, options.credentials != FetchOptions::Credentials::Omit, options.redirect == FetchOptions::Redirect::Follow, WTF::move(completionHandler));','UNUSED_PARAM(frame); UNUSED_PARAM(request); UNUSED_PARAM(options); completionHandler(ResourceError { ResourceError::Type::Cancellation }, ResourceResponse { });')
open(p,'w').write(s)
PY
CC=~/meridian/bin13/x86_64-aros-gcc
$CC -O2 -w -I$S/include/cairo -I. -c meridien_ui.c -o meridien_ui.o 2>&1 | head -40
for f in InProcessIDBServer sanp_idb sanp_audio sanp_stubs meridien_engine SanpLoadScheduler ui_entry arosmain TestPage; do
  $CXX $FLAGS $DEFS $INCS -I$S/include/cairo -I. -I$HOME/webkit-new/Source/WebCore/testing -I$HOME/webkit-new/Source/WebCore/editing -c $f.cpp -o $f.o 2>&1 | grep -E "error|Error" -A3 | head -30
done
L=$B/lib
$CXX -O2 -Wl,--disable-new-dtags meridien_engine.o sanp_audio.o sanp_stubs.o sanp_idb.o InProcessIDBServer.o SanpLoadScheduler.o meridien_ui.o ui_entry.o arosmain.o TestPage.o -o meridien \
  $L/libWebCore.a $L/libJavaScriptCore.a $L/libPAL.a $L/libWTF.a $L/libbmalloc.a \
  $S/lib/libcairo.a $S/lib/libpixman-1.a $S/lib/libfontconfig.a $S/lib/libfreetype.a $S/lib/libharfbuzz-icu.a $S/lib/libharfbuzz.a \
  $S/lib/libxslt.a $S/lib/libexslt.a $S/lib/libxml2.a $S/lib/libexpat.a $S/lib/libsqlite3.a $S/lib/libcurl.a $S/lib/libssl.a $S/lib/libcrypto.a $S/lib/libpsl.a \
  $S/lib/libzstd.a $S/lib/libwebp.a $S/lib/libwebpdemux.a $S/lib/libpng.a $S/lib/libjpeg.a $S/lib/libz.a $S/lib/liblzma.a $S/lib/libiconv.a \
  $S/lib/libicui18n.a $S/lib/libicuuc.a $S/lib/libicudata.a > link.log 2>&1
echo "link rc=$?"; grep -c "undefined reference" link.log; grep "undefined reference" link.log | head
