#ifndef FILENAMETEMPLATEENGINE_H
#define FILENAMETEMPLATEENGINE_H

#include <QDateTime>
#include <QString>

class FilenameTemplateEngine
{
public:
    struct Context {
        QDateTime timestamp = QDateTime::currentDateTime();
        QString type = QStringLiteral("Screenshot");
        QString prefix;
        int width = -1;
        int height = -1;
        QString monitor;
        QString windowTitle;
        QString appName;
        int regionIndex = -1;
        QString ext = QStringLiteral("png");
        QString dateFormat = QStringLiteral("yyyyMMdd_HHmmss");
        int counter = 0;
        QString outputDir;
        bool reserveSaveFileSuffix = false;
    };

    struct Result {
        QString filename;
        bool usedFallback = false;
        QString error;
    };

    static QString defaultTemplate();

    static Result renderFilename(const QString& templ, const Context& context);

    // Pure name generation, without reserving or examining the filesystem.
    // attempt 0 is the initial name; a non-empty uuidSuffix selects the fallback.
    static QString collisionFilename(const QString& templ, const Context& context,
                                      const QString& initialFilename, int attempt,
                                      const QString& uuidSuffix = {});

    static QString buildUniqueFilePath(const QString& outputDir,
                                       const QString& templ,
                                       const Context& context,
                                       int maxAttempts = 100,
                                       QString* error = nullptr,
                                       bool* usedFallback = nullptr);

    static QString sanitizeFilename(const QString& raw);

private:
    friend class tst_FilenameTemplateEngine;
    static QString ensureExtension(const QString& filename, const QString& ext);
    static QString enforceLengthLimit(const QString& filename, const Context& context,
                                      const QString& collisionSuffix = {});
    enum class LengthUnit { Utf16, Utf8Bytes, DecomposedUtf16 };
    static QString limitFilenameComponent(const QString& filename, int limit, LengthUnit unit,
                                          const QString& collisionSuffix = {});
    static QString appendCounter(const QString& filename, int counter);
    static bool hasCounterToken(const QString& templ);
};

#endif // FILENAMETEMPLATEENGINE_H
