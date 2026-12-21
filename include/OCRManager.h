#ifndef OCRMANAGER_H
#define OCRMANAGER_H

#include <QList>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>

#include "detection/OCRTypes.h"

class QThread;

// Callback type for async OCR results with structured blocks
using OCRCallback = std::function<void(const OCRResult &result)>;

/**
 * @brief Information about an available OCR language.
 */
struct OCRLanguageInfo {
    QString code;        ///< Language code (e.g., "en-US", "zh-Hant", "ja-JP")
    QString nativeName;  ///< Native name (e.g., "English", "繁體中文", "日本語")
    QString englishName; ///< English name (e.g., "English", "Traditional Chinese", "Japanese")
};

struct OCRLanguageQueryResult {
    QList<OCRLanguageInfo> languages;
    bool success = false;
};

class OCRManager : public QObject
{
    Q_OBJECT

public:
    explicit OCRManager(QObject *parent = nullptr);
    ~OCRManager();

    /**
     * @brief Get list of available OCR languages on this system.
     * @return List of available languages with their display names.
     */
    static QList<OCRLanguageInfo> availableLanguages();

    /**
     * @brief Query available OCR languages and report whether enumeration succeeded.
     * @return Query result containing languages and a success flag.
     */
    static OCRLanguageQueryResult queryAvailableLanguages();

    /**
     * @brief Set the recognition languages in priority order.
     * @param languageCodes List of language codes, first = highest priority.
     */
    void setRecognitionLanguages(const QStringList &languageCodes);

    /**
     * @brief Get the current recognition languages.
     * @return List of language codes in priority order.
     */
    QStringList recognitionLanguages() const;

    /**
     * @brief Perform OCR on the given pixmap.
     * @param pixmap The image to recognize text from.
     * @param callback Callback for async structured result delivery.
     */
    void recognizeText(const QPixmap &pixmap, const OCRCallback &callback);

    /**
     * @brief Check if OCR is available on this platform.
     * @return true if OCR engine is available.
     */
    static bool isAvailable();

    // Vision can compile its models on the first request for a language list.
#ifdef Q_OS_MACOS
    static bool needsModelWarmup(const QStringList& languages);
#else
    static constexpr bool needsModelWarmup(const QStringList&) { return false; }
#endif

signals:
    void recognitionComplete(const OCRResult &result);

private:
    void beginShutdown();

    QStringList m_languages{"en-US"};
    QSet<QThread*> m_activeWorkers;
    bool m_shuttingDown = false;
    static constexpr int kWorkerShutdownTimeoutMs = 1500;
};

#endif // OCRMANAGER_H
