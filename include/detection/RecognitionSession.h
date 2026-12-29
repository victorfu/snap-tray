#pragma once

#include "OCRManager.h"
#include "QRCodeManager.h"
#include "detection/TableDetector.h"
#include <QFuture>

#include <QPointer>
#include <QTimer>
#include <optional>

class OCRResultViewModel;
class QRCodeResultViewModel;
class ToolbarViewModelBase;
class QWidget;
class QMenu;

// One owner and one snapshot per session. Each engine has one active job
// and at most one replacement, even across rapid selection changes.
class RecognitionSession final : public QObject
{
    Q_OBJECT
public:
    struct Key {
        qint64 image;
        quint64 revision;
        QRect nativeRect;
        QStringList languages;
        int radius = 0;
        int rotation = 0;
        bool flipX = false;
        bool flipY = false;
        QRectF sample;
        bool operator==(const Key& other) const;
    };
    enum class Action { CopyLink, OpenLink, CopyEmail, CopyTable, CopyQR, CopyText };
    struct Suggestion { Action action; QString value; };
    using KeyReader = std::function<Key()>;
    using Snapshot = std::function<QPixmap()>;
    using OCRRunner = std::function<void(const QPixmap&, const OCRCallback&)>;
    using QRRunner = std::function<void(const QPixmap&, const QRDecodeCallback&)>;
    using TextReady = std::function<void(const OCRResult&, const QPixmap&)>;
    using CodeReady = std::function<void(const QRDecodeResult&, const QPixmap&)>;

    RecognitionSession(QWidget* host, KeyReader key, Snapshot snapshot, OCRRunner text, QRRunner code);
    void attach(ToolbarViewModelBase* toolbar, std::function<bool()> eligible);
    void schedule();
    void invalidate();
    void requestText(TextReady done);
    void startLiveText(QRect area = {});
    void requestCode(CodeReady done);
    void followResult(OCRResultViewModel* editor);
    void followResult(QRCodeResultViewModel* editor);
    QFuture<TableDetectionResult> analysisFor(const OCRResult& result) const;
    QList<Suggestion> suggestions() const;
    static QList<Suggestion> classify(const QString& text, const QString& tsv, const QString& code);

signals:
    void invalidated();

private:
    template<typename Result> struct Lane {
        std::optional<Result> result;
        QList<std::function<void(const Result&, const QPixmap&)>> listeners;
        bool pending = false;
        bool running = false;
        quint64 serial = 0;
        quint64 epoch = 0;
        QTimer timeout;
    };
    template<typename Result, typename Runner>
    void dispatch(Lane<Result>& lane, const Runner& runner);
    bool prepare();
    void publish();
    void showMenu();
    QWidget* m_host;
    KeyReader m_readKey;
    Snapshot m_snapshot;
    OCRRunner m_textRunner;
    QRRunner m_codeRunner;
    QPointer<ToolbarViewModelBase> m_toolbar;
    QPointer<QMenu> m_menu;
    std::function<bool()> m_eligible;
    QTimer m_settle;
    std::optional<Key> m_key;
    QPixmap m_pixels;
    quint64 m_epoch = 0;
    Lane<OCRResult> m_text;
    Lane<QRDecodeResult> m_code;
    QString m_tsv;
    QFuture<TableDetectionResult> m_analysis;
    friend class TestRecognitionSession;
};
