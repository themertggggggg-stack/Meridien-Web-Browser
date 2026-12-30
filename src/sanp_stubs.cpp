// Platform pieces the Meridien engine needs from WebCore that the SanpOS port has not got yet:
// a real FFT for Web Audio, and drag and drop in-page behaviour (the Workbench does not offer system drag sessions).
#include "config.h"

#include <AudioBus.h>
#include <AudioFileReader.h>
#include <Color.h>
#include <DocumentFragment.h>
#include <DragController.h>
#include <DragData.h>
#include <Editor.h>
#include <FFTFrame.h>
#include <Pasteboard.h>
#include <cmath>
#include <vector>
#include <wtf/MathExtras.h>

namespace WebCore {

// ---------------------------------------------------------------- FFT
// Layout follows the other ports: realData/imagData hold fftSize/2+1 bins, forward is unscaled,
// the inverse scales by 1/N.
static const int kMinPow2 = 2;

static size_t binCount(unsigned n) { return n / 2 + 1; }

static void fftInPlace(std::vector<double>& re, std::vector<double>& im, bool inverse)
{
    const size_t n = re.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = 2 * 3.14159265358979323846 / double(len) * (inverse ? 1 : -1);
        double wr = cos(ang), wi = sin(ang);
        for (size_t i = 0; i < n; i += len) {
            double cr = 1, ci = 0;
            for (size_t k = 0; k < len / 2; ++k) {
                size_t a = i + k, b = i + k + len / 2;
                double tr = re[b] * cr - im[b] * ci;
                double ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr; im[a] += ti;
                double ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

FFTFrame::FFTFrame(unsigned fftSize)
    : m_FFTSize(fftSize)
    , m_log2FFTSize(static_cast<unsigned>(log2(fftSize)))
    , m_realData(binCount(fftSize))
    , m_imagData(binCount(fftSize))
{
}

FFTFrame::FFTFrame()
    : m_FFTSize(0)
    , m_log2FFTSize(0)
{
}

FFTFrame::FFTFrame(const FFTFrame& frame)
    : m_FFTSize(frame.m_FFTSize)
    , m_log2FFTSize(frame.m_log2FFTSize)
    , m_realData(binCount(frame.m_FFTSize))
    , m_imagData(binCount(frame.m_FFTSize))
{
    memcpySpan(m_realData.span(), frame.realData().span());
    memcpySpan(m_imagData.span(), frame.imagData().span());
}

FFTFrame::~FFTFrame() = default;

void FFTFrame::initialize() { }

int FFTFrame::minFFTSize() { return 1 << kMinPow2; }

void FFTFrame::doFFT(std::span<const float> data)
{
    const size_t n = m_FFTSize;
    std::vector<double> re(n), im(n, 0.0);
    for (size_t i = 0; i < n; ++i)
        re[i] = data[i];
    fftInPlace(re, im, false);
    auto r = m_realData.span();
    auto m = m_imagData.span();
    for (size_t i = 0; i < binCount(n); ++i) {
        r[i] = float(re[i]);
        m[i] = float(im[i]);
    }
}

void FFTFrame::doInverseFFT(std::span<float> data)
{
    const size_t n = m_FFTSize;
    std::vector<double> re(n), im(n);
    auto r = m_realData.span();
    auto m = m_imagData.span();
    for (size_t i = 0; i < binCount(n); ++i) {
        re[i] = r[i];
        im[i] = m[i];
    }
    for (size_t i = 1; i < n / 2; ++i) { // mirror: conjugate symmetry of a real signal
        re[n - i] = r[i];
        im[n - i] = -m[i];
    }
    fftInPlace(re, im, true);
    for (size_t i = 0; i < n; ++i)
        data[i] = float(re[i] / double(n));
}

// ---------------------------------------------------------------- audio resources
RefPtr<AudioBus> AudioBus::loadPlatformResource(const char*, float) { return nullptr; }
RefPtr<AudioBus> createBusFromInMemoryAudioFile(std::span<const uint8_t>, bool, float) { return nullptr; }

// ---------------------------------------------------------------- drag and drop
const int DragController::MaxOriginalImageArea = 1500 * 1500;
const int DragController::DragIconRightInset = 7;
const int DragController::DragIconBottomInset = 3;
const float DragController::DragImageAlpha = 0.75f;

const IntSize& DragController::maxDragImageSize()
{
    static const IntSize size(400, 400);
    return size;
}

void DragController::cleanupAfterSystemDrag() { }
void DragController::declareAndWriteDragImage(DataTransfer&, Element&, const URL&, const String&) { }
std::optional<DragOperation> DragController::dragOperation(const DragData&) { return std::nullopt; }
bool DragController::isCopyKeyDown(const DragData&) { return false; }

bool DragData::containsURL(FilenameConversionPolicy) const { return false; }
bool DragData::containsPlainText() const { return false; }
bool DragData::containsCompatibleContent(DraggingPurpose) const { return false; }
String DragData::asURL(FilenameConversionPolicy, String*) const { return { }; }
String DragData::asPlainText() const { return { }; }
Vector<String> DragData::asFilenames() const { return { }; }
Color DragData::asColor() const { return { }; }
bool DragData::canSmartReplace() const { return false; }
bool DragData::containsColor() const { return false; }
bool DragData::containsFiles() const { return false; }
unsigned DragData::numberOfFiles() const { return 0; }
bool DragData::shouldMatchStyleOnDrop() const { return false; }

std::unique_ptr<Pasteboard> Pasteboard::createForDragAndDrop(std::unique_ptr<PasteboardContext>&& context)
{
    return makeUnique<Pasteboard>(WTF::move(context));
}

std::unique_ptr<Pasteboard> Pasteboard::create(const DragData&)
{
    return makeUnique<Pasteboard>(std::unique_ptr<PasteboardContext> { });
}

void Pasteboard::setDragImage(DragImage, const IntPoint&) { }

RefPtr<DocumentFragment> Editor::webContentFromPasteboard(Pasteboard&, const SimpleRange&, bool, bool& chosePlainText)
{
    chosePlainText = false;
    return nullptr;
}

} // namespace WebCore
