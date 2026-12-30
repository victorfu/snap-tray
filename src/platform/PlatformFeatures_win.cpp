#include "PlatformFeatures.h"
#include <QDesktopServices>
#include <QUrl>
#include "platform/ClipboardImageFile.h"
#include "OCRManager.h"
#include "WindowDetector.h"
#include "platform/PathEnvUtils_win.h"
#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSettings>
#include <QWindowsMimeConverter>

#include <cstring>
#include <utility>
#include <windows.h>
#include <ole2.h>

namespace {

// Qt 6.12 writes a second set of RGB masks after the V5 header (#534).
// Windows reads those 12 bytes as the first three pixels of CF_BITMAP.
class ClipboardDibV5Converter final : public QWindowsMimeConverter
{
public:
    bool canConvertFromMime(const FORMATETC& format, const QMimeData* data) const override
    {
        return format.cfFormat == CF_DIBV5 && (format.tymed & TYMED_HGLOBAL) && data->hasImage();
    }

    bool convertFromMime(const FORMATETC& format, const QMimeData* data,
                         STGMEDIUM* medium) const override
    {
        if (!canConvertFromMime(format, data))
            return false;
        auto image = qvariant_cast<QImage>(data->imageData());
        const auto rowBytes = size_t(image.width()) * sizeof(QRgb);
        const auto pixelBytes = quint64(rowBytes) * image.height();
        if (image.isNull() || pixelBytes > MAXDWORD - sizeof(BITMAPV5HEADER))
            return false;

        // DIBV5 stores straight alpha. Only copy visible pixels, never scanline padding.
        image = std::move(image).convertToFormat(QImage::Format_ARGB32);
        if (image.isNull())
            return false;

        BITMAPV5HEADER header{};
        header.bV5Size = sizeof(header);
        header.bV5Width = image.width();
        header.bV5Height = image.height();
        header.bV5Planes = 1;
        header.bV5BitCount = WORD(image.depth());
        header.bV5Compression = BI_BITFIELDS;
        header.bV5SizeImage = DWORD(pixelBytes);
        header.bV5RedMask = 0x00ff0000;
        header.bV5GreenMask = 0x0000ff00;
        header.bV5BlueMask = 0x000000ff;
        header.bV5AlphaMask = 0xff000000;
        header.bV5CSType = LCS_sRGB;
        header.bV5Intent = LCS_GM_IMAGES;

        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(header) + header.bV5SizeImage);
        if (!memory)
            return false;
        auto* out = static_cast<uchar*>(GlobalLock(memory));
        if (!out) {
            GlobalFree(memory);
            return false;
        }
        std::memcpy(out, &header, sizeof(header));
        out += sizeof(header);
        for (int y = image.height() - 1; y >= 0; --y) {
            std::memcpy(out, image.constScanLine(y), rowBytes);
            out += rowBytes;
        }
        GlobalUnlock(memory);
        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = memory;
        medium->pUnkForRelease = nullptr;
        return true;
    }

    // Qt still advertises the formats and handles paste, PNG, CF_DIB and files.
    QList<FORMATETC> formatsForMime(const QString&, const QMimeData*) const override { return {}; }
    bool canConvertToMime(const QString&, IDataObject*) const override { return false; }
    QVariant convertToMime(const QString&, IDataObject*, QMetaType) const override { return {}; }
    QString mimeForFormat(const FORMATETC&) const override { return {}; }
};

void broadcastEnvironmentChange()
{
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
        reinterpret_cast<LPARAM>(L"Environment"), SMTO_ABORTIFHUNG, 5000, nullptr);
}

} // namespace

PlatformFeatures& PlatformFeatures::instance()
{
    static PlatformFeatures instance;
    return instance;
}

PlatformFeatures::PlatformFeatures()
    : m_capabilities(SnapTray::currentPlatformCapabilities())
    , m_ocrAvailable(m_capabilities.supportsOCR && OCRManager::isAvailable())
    , m_windowDetectionAvailable(m_capabilities.supportsWindowDetection)
{
    // The Windows platform plugin owns registered converters until GUI shutdown.
    if (QGuiApplication::platformName() == QStringLiteral("windows"))
        new ClipboardDibV5Converter;
}

PlatformFeatures::~PlatformFeatures() = default;

const SnapTray::PlatformCapabilities& PlatformFeatures::capabilities() const
{
    return m_capabilities;
}

bool PlatformFeatures::isOCRAvailable() const
{
    return m_ocrAvailable;
}

OCRManager* PlatformFeatures::createOCRManager(QObject* parent) const
{
    if (!m_ocrAvailable) {
        return nullptr;
    }
    return new OCRManager(parent);
}

WindowDetector* PlatformFeatures::createWindowDetector(QObject* parent) const
{
    if (!m_windowDetectionAvailable) {
        return nullptr;
    }
    return new WindowDetector(parent);
}

QPixmap PlatformFeatures::createTrayPixmap() const
{
    const int size = 32;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);

    // Capsule background - Indigo
    QPainterPath bgPath;
    bgPath.addRoundedRect(0, 0, size, size, size / 2, size / 2);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#6366F1"));
    painter.drawPath(bgPath);

    // Lightning bolt - Amber with light yellow stroke
    QPainterPath lightningPath;
    lightningPath.moveTo(19, 3);
    lightningPath.lineTo(8, 17);
    lightningPath.lineTo(15, 17);
    lightningPath.lineTo(13, 29);
    lightningPath.lineTo(24, 14);
    lightningPath.lineTo(17, 14);
    lightningPath.closeSubpath();

    painter.setPen(QPen(QColor("#FEF3C7"), 1));
    painter.setBrush(QColor("#FBBF24"));
    painter.drawPath(lightningPath);

    return pixmap;
}

bool PlatformFeatures::copyImageOnlyPersistently(const QImage& image) const
{
    if (image.isNull()) {
        return false;
    }

    auto* clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return false;

    QByteArray pngData;
    QBuffer buffer(&pngData);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return false;

    auto* mimeData = new QMimeData;
    mimeData->setData(QStringLiteral("image/png"), pngData);
    mimeData->setImageData(image);
    clipboard->setMimeData(mimeData);
    // Qt discards the data object if OleSetClipboard fails. Flush while this
    // object still owns the clipboard so pixels remain available after CLI exit.
    return clipboard->ownsClipboard() && SUCCEEDED(OleFlushClipboard());
}

bool PlatformFeatures::clipboardIsDefinitelyEmpty()
{
    if (!OpenClipboard(nullptr))
        return false;
    SetLastError(ERROR_SUCCESS);
    const bool empty = CountClipboardFormats() == 0 && GetLastError() == ERROR_SUCCESS;
    CloseClipboard();
    return empty;
}

bool PlatformFeatures::clipboardImageIsFileIcon()
{
    return false;   // Explorer and X11 file managers put no icon next to copied files.
}

bool PlatformFeatures::isShortcutReservedBySystem(const QKeySequence&)
{
    return false;
}

quint64 PlatformFeatures::nativeClipboardRevision()
{
    return GetClipboardSequenceNumber();
}

PlatformFeatures::ClipboardCopyResult PlatformFeatures::publishClipboardImageFile(
    const QImage& image, SnapTray::ClipboardImageFile& file, bool includePixels, bool persistent) const
{
    Q_UNUSED(persistent);
    auto* clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return ClipboardCopyResult::Failed;
    auto* data = new QMimeData;
    data->setUrls({QUrl::fromLocalFile(file.path)});
    if (includePixels) {
        data->setImageData(image);
        data->setData(QStringLiteral("image/png"), file.png);
    }
    clipboard->setMimeData(data);
    file.offeredToClipboard = true;
    // Materialize the OLE data object now so Explorer can paste after exit.
    if (!clipboard->ownsClipboard() || FAILED(OleFlushClipboard()) || !IsClipboardFormatAvailable(CF_HDROP))
        return ClipboardCopyResult::Incomplete;
    return ClipboardCopyResult::Success;
}

QString PlatformFeatures::getAppExecutablePath() const
{
    return QCoreApplication::applicationDirPath();
}

bool PlatformFeatures::openNetworkSettings()
{
    return QDesktopServices::openUrl(QUrl(QStringLiteral("windowsdefender://network")))
        || QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:network-status")));
}

bool PlatformFeatures::isCLIInstalled() const
{
    QSettings env("HKEY_CURRENT_USER\\Environment", QSettings::NativeFormat);
    const QStringList entries = PathEnvUtils::splitPathEntries(env.value("Path").toString());
    return PathEnvUtils::containsPathEntry(entries, getAppExecutablePath());
}

bool PlatformFeatures::installCLI() const
{
    QSettings env("HKEY_CURRENT_USER\\Environment", QSettings::NativeFormat);
    const QString appDir = QDir::toNativeSeparators(getAppExecutablePath());
    const QStringList currentEntries = PathEnvUtils::splitPathEntries(env.value("Path").toString());
    const auto result = PathEnvUtils::installPathEntry(currentEntries, appDir);

    if (!PathEnvUtils::persistPathEntries(env, result)) return false;
    if (result.changed) broadcastEnvironmentChange();
    return true;
}

bool PlatformFeatures::uninstallCLI() const
{
    QSettings env("HKEY_CURRENT_USER\\Environment", QSettings::NativeFormat);
    const QStringList currentEntries = PathEnvUtils::splitPathEntries(env.value("Path").toString());
    const auto result = PathEnvUtils::uninstallPathEntry(currentEntries, getAppExecutablePath());

    if (!PathEnvUtils::persistPathEntries(env, result)) return false;
    if (result.changed) broadcastEnvironmentChange();
    return true;
}
