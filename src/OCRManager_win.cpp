#include "OCRManager.h"
#include "utils/OCRImageUtils.h"
#include "utils/OCRTextUtils.h"
#include <QDebug>
#include <QImage>
#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <utility>
#include <algorithm>
#include <limits>

#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>

#pragma comment(lib, "windowsapp")

using namespace winrt;
using namespace Windows::Foundation;
using namespace Windows::Media::Ocr;
using namespace Windows::Graphics::Imaging;
using namespace Windows::Storage::Streams;

// IMemoryBufferByteAccess interface for accessing raw buffer data
// Use __declspec approach to avoid MIDL_INTERFACE macro and IUnknown ambiguity with C++/WinRT
struct __declspec(uuid("5b0d3235-4dba-4d44-865e-8f1d0e4fd04d")) __declspec(novtable)
IMemoryBufferByteAccess : ::IUnknown
{
    virtual HRESULT __stdcall GetBuffer(
        uint8_t **value,
        uint32_t *capacity) = 0;
};

namespace {

// Map BCP-47 language codes to Windows language tags
QString mapToWindowsLanguageTag(const QString &bcp47)
{
    // Windows uses region codes (zh-TW, zh-CN) instead of script subtags (zh-Hant, zh-Hans)
    if (bcp47 == "zh-Hant") {
        return "zh-TW";
    } else if (bcp47 == "zh-Hans") {
        return "zh-CN";
    }
    return bcp47;
}

// Map Windows language tags back to BCP-47 codes
QString mapToBcp47(const QString &winTag)
{
    // Convert Windows region codes to BCP-47 script subtags
    if (winTag == "zh-TW" || winTag == "zh-Hant-TW") {
        return "zh-Hant";
    } else if (winTag == "zh-CN" || winTag == "zh-Hans-CN") {
        return "zh-Hans";
    }
    return winTag;
}

// Try to create OCR engine with preferred languages
OcrEngine tryCreateOcrEngine(const QStringList &preferredLanguages)
{
    // Try each preferred language in order
    for (const QString &langCode : preferredLanguages) {
        try {
            // Convert BCP-47 codes to Windows format
            QString winLangCode = mapToWindowsLanguageTag(langCode);

            Windows::Globalization::Language lang(winLangCode.toStdWString().c_str());
            if (OcrEngine::IsLanguageSupported(lang)) {
                OcrEngine engine = OcrEngine::TryCreateFromLanguage(lang);
                if (engine) {
                    qDebug() << "OCRManager: Created engine for language:" << langCode;
                    return engine;
                }
            }
        } catch (...) {
            // Language not available, try next
            continue;
        }
    }

    // Fall back to user profile languages
    qDebug() << "OCRManager: Falling back to user profile languages";
    return OcrEngine::TryCreateFromUserProfileLanguages();
}

// Convert QImage to SoftwareBitmap
SoftwareBitmap qImageToSoftwareBitmap(const QImage &image)
{
    const QImage rgbaImage = OCRImageUtils::winRtPixels(image);
    int width = rgbaImage.width();
    int height = rgbaImage.height();

    // Create SoftwareBitmap
    SoftwareBitmap bitmap(BitmapPixelFormat::Rgba8, width, height, BitmapAlphaMode::Premultiplied);

    // Copy pixel data
    {
        BitmapBuffer buffer = bitmap.LockBuffer(BitmapBufferAccessMode::Write);
        auto reference = buffer.CreateReference();
        auto byteAccess = reference.as<IMemoryBufferByteAccess>();

        uint8_t* destData = nullptr;
        uint32_t destCapacity = 0;
        winrt::check_hresult(byteAccess->GetBuffer(&destData, &destCapacity));

        const uint8_t* srcData = rgbaImage.constBits();
        int srcBytesPerLine = rgbaImage.bytesPerLine();
        int destBytesPerLine = width * 4;

        for (int y = 0; y < height; ++y) {
            memcpy(destData + y * destBytesPerLine,
                   srcData + y * srcBytesPerLine,
                   destBytesPerLine);
        }
    }

    return bitmap;
}

// Worker thread for OCR processing
class OcrWorker : public QThread
{
public:
    OcrWorker(const QImage &image, const QStringList &languages, QObject *parent = nullptr)
        : QThread(parent)
        , m_image(image)
        , m_languages(languages)
    {
    }

    OCRResult result() const { return m_result; }

protected:
    void run() override
    {
        if (isInterruptionRequested()) {
            return;
        }

        // Initialize WinRT for this thread
        // Handle case where apartment is already initialized in a different mode
        bool apartmentInitialized = false;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            apartmentInitialized = true;
        } catch (const winrt::hresult_error& ex) {
            // RPC_E_CHANGED_MODE (0x80010106) means apartment already initialized
            // in different mode - this is OK, we can still use WinRT APIs
            if (ex.code() != HRESULT(0x80010106)) {
                m_result.success = false;
                m_result.error = QString::fromStdWString(std::wstring(ex.message()));
                return;
            }
        }

        try {
            OcrEngine engine = tryCreateOcrEngine(m_languages);
            if (!engine) {
                m_result.success = false;
                m_result.error = QStringLiteral("Failed to create OCR engine. "
                    "Please install OCR language packs in Windows Settings.");
                goto cleanup;
            }

            if (isInterruptionRequested()) {
                goto cleanup;
            }

            qDebug() << "OCRManager: Starting text recognition with languages:" << m_languages;

            const auto engineLimit = OcrEngine::MaxImageDimension();
            const int maxDimension = static_cast<int>((std::min)(
                engineLimit, static_cast<uint32_t>((std::numeric_limits<int>::max)())));
            // WinRT retains more detail at glyph edges with premultiplied alpha.
            const QImage recognitionImage = OCRImageUtils::withContrast(
                OCRImageUtils::fitForRecognition(m_image, maxDimension), OCRImageUtils::AlphaMode::Preserve);
            if (recognitionImage.isNull()) {
                m_result.error = QStringLiteral("Failed to prepare image for OCR.");
                goto cleanup;
            }
            SoftwareBitmap bitmap = qImageToSoftwareBitmap(recognitionImage);
            OcrResult result = engine.RecognizeAsync(bitmap).get();

            if (isInterruptionRequested()) {
                goto cleanup;
            }

            QStringList lines;
            QVector<OCRTextBlock> blocks;

            for (const auto& line : result.Lines()) {
                QStringList words;

                for (const auto& word : line.Words()) {
                    const QString wordText = QString::fromStdWString(std::wstring(word.Text())).trimmed();
                    if (wordText.isEmpty()) {
                        continue;
                    }
                    words.append(wordText);

                    const Windows::Foundation::Rect winRect = word.BoundingRect();

                    OCRTextBlock block;
                    block.text = wordText;
                    block.boundingRect = OCRImageUtils::normalizedBoundingRect(
                        QRectF(winRect.X, winRect.Y, winRect.Width, winRect.Height), recognitionImage.size());
                    block.confidence = -1.0f;
                    blocks.push_back(block);
                }
                if (!words.isEmpty()) {
                    lines.append(OCRTextUtils::joinWords(words));
                }
            }

            m_result.text = lines.join(QStringLiteral("\n")).trimmed();
            m_result.blocks = std::move(blocks);
            m_result.success = !m_result.text.isEmpty();
            if (!m_result.success) {
                m_result.error = ocrNoTextDetectedError();
            }

        } catch (const winrt::hresult_error& ex) {
            m_result.success = false;
            m_result.error = QString::fromStdWString(std::wstring(ex.message()));
        } catch (const std::exception& ex) {
            m_result.success = false;
            m_result.error = QString::fromUtf8(ex.what());
        } catch (...) {
            m_result.success = false;
            m_result.error = QStringLiteral("Unknown error during OCR processing");
        }

cleanup:
        if (apartmentInitialized) {
            winrt::uninit_apartment();
        }
    }

private:
    QImage m_image;
    QStringList m_languages;
    OCRResult m_result;
};

QMutex& availableLanguagesCacheMutex()
{
    static QMutex mutex;
    return mutex;
}

QList<OCRLanguageInfo>& availableLanguagesCache()
{
    static QList<OCRLanguageInfo> cache;
    return cache;
}

bool& availableLanguagesCacheReady()
{
    static bool ready = false;
    return ready;
}

struct AvailableLanguageQueryResult {
    QList<OCRLanguageInfo> languages;
    bool success = false;
};

AvailableLanguageQueryResult performAvailableLanguageQuery()
{
    AvailableLanguageQueryResult result;

    bool apartmentInitialized = false;
    try {
        // Initialize WinRT if needed
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            apartmentInitialized = true;
        } catch (const winrt::hresult_error& ex) {
            if (ex.code() != HRESULT(0x80010106)) {
                throw;
            }
        }

        auto languages = OcrEngine::AvailableRecognizerLanguages();

        for (const auto& lang : languages) {
            OCRLanguageInfo info;
            QString tag = QString::fromStdWString(std::wstring(lang.LanguageTag()));
            info.code = mapToBcp47(tag);
            info.nativeName = QString::fromStdWString(std::wstring(lang.NativeName()));
            info.englishName = QString::fromStdWString(std::wstring(lang.DisplayName()));
            result.languages.append(info);
        }

        result.success = true;
        qDebug() << "OCRManager: Found" << result.languages.size() << "available languages";

    } catch (const winrt::hresult_error& ex) {
        qDebug() << "OCRManager: Failed to enumerate languages:"
                 << QString::fromStdWString(std::wstring(ex.message()));
    } catch (...) {
        qDebug() << "OCRManager: Unknown error enumerating languages";
    }

    if (apartmentInitialized) {
        winrt::uninit_apartment();
    }

    return result;
}

} // anonymous namespace

OCRManager::OCRManager(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<OCRResult>("OCRResult");
}

OCRManager::~OCRManager()
{
    beginShutdown();
}

void OCRManager::beginShutdown()
{
    m_shuttingDown = true;

    const auto workers = m_activeWorkers.values();
    for (QThread* worker : workers) {
        if (!worker) {
            continue;
        }
        worker->requestInterruption();
    }

    for (QThread* worker : workers) {
        if (!worker) {
            continue;
        }

        if (worker->isRunning()) {
            if (!worker->wait(kWorkerShutdownTimeoutMs)) {
                qWarning() << "OCRManager: Worker thread did not stop within timeout";
                QObject::disconnect(worker, nullptr, this, nullptr);
                continue;
            }
        }

        m_activeWorkers.remove(worker);
        delete worker;
    }

    m_activeWorkers.clear();
}

bool OCRManager::isAvailable()
{
    try {
        // Try to initialize WinRT apartment, but ignore error if already initialized
        // Qt applications may already have COM/WinRT initialized in a different mode
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error& ex) {
            // RPC_E_CHANGED_MODE (0x80010106) means apartment already initialized in different mode
            // This is OK - we can still use WinRT APIs
            if (ex.code() != HRESULT(0x80010106)) {
                throw; // Re-throw other errors
            }
        }

        // Try with default language (en-US) to check availability
        OcrEngine engine = tryCreateOcrEngine({"en-US"});
        return engine != nullptr;
    } catch (...) {
        return false;
    }
}

void OCRManager::recognizeText(const QPixmap &pixmap, const OCRCallback &callback)
{
    if (m_shuttingDown) {
        if (callback) {
            OCRResult result;
            result.success = false;
            result.error = QStringLiteral("OCR manager is shutting down");
            callback(result);
        }
        return;
    }

    if (pixmap.isNull()) {
        OCRResult result;
        result.success = false;
        result.error = QStringLiteral("Invalid pixmap provided for OCR");
        if (callback) {
            callback(result);
        }
        emit recognitionComplete(result);
        return;
    }

    QImage image = pixmap.toImage();
    OcrWorker *worker = new OcrWorker(image, m_languages, nullptr);
    m_activeWorkers.insert(worker);

    connect(worker, &QThread::finished, worker, &QObject::deleteLater);

    connect(worker, &QThread::finished, this, [this, worker, callback]() {
        m_activeWorkers.remove(worker);

        const OCRResult result = worker->result();

        if (!m_shuttingDown) {
            if (callback) {
                callback(result);
            }
            emit recognitionComplete(result);
        }
    });

    worker->start();
}

QList<OCRLanguageInfo> OCRManager::availableLanguages()
{
    {
        QMutexLocker locker(&availableLanguagesCacheMutex());
        if (availableLanguagesCacheReady()) {
            return availableLanguagesCache();
        }
    }

    const AvailableLanguageQueryResult queryResult = performAvailableLanguageQuery();

    QMutexLocker locker(&availableLanguagesCacheMutex());
    if (!availableLanguagesCacheReady() && queryResult.success) {
        availableLanguagesCache() = queryResult.languages;
        availableLanguagesCacheReady() = true;
    }
    return availableLanguagesCacheReady() ? availableLanguagesCache() : queryResult.languages;
}

OCRLanguageQueryResult OCRManager::queryAvailableLanguages()
{
    {
        QMutexLocker locker(&availableLanguagesCacheMutex());
        if (availableLanguagesCacheReady()) {
            return OCRLanguageQueryResult{availableLanguagesCache(), true};
        }
    }

    const AvailableLanguageQueryResult queryResult = performAvailableLanguageQuery();

    QMutexLocker locker(&availableLanguagesCacheMutex());
    if (!availableLanguagesCacheReady() && queryResult.success) {
        availableLanguagesCache() = queryResult.languages;
        availableLanguagesCacheReady() = true;
    }
    if (availableLanguagesCacheReady()) {
        return OCRLanguageQueryResult{availableLanguagesCache(), true};
    }

    return OCRLanguageQueryResult{queryResult.languages, queryResult.success};
}

void OCRManager::setRecognitionLanguages(const QStringList &languageCodes)
{
    m_languages = languageCodes;
    qDebug() << "OCRManager: Recognition languages set to:" << m_languages;
}

QStringList OCRManager::recognitionLanguages() const
{
    return m_languages;
}
