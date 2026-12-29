#include "qml/OCRResultViewModel.h"
#include "detection/TableDetector.h"
#include "utils/VerticalCJKNormalizer.h"

#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QVariantMap>
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>
#include <QTextBoundaryFinder>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>

OCRResultViewModel::OCRResultViewModel(QObject* parent)
    : QObject(parent)
{
    connect(this, &OCRResultViewModel::resultSet, this, &OCRResultViewModel::formatsChanged);
}

namespace {
struct VerticalImage {
    QImage image;
    VerticalCJKNormalizer::Rejection rejection = VerticalCJKNormalizer::Rejection::InvalidImage;
};
} // namespace

void OCRResultViewModel::setOCRResult(const OCRResult& result, QFuture<TableDetectionResult> analysis)
{
    m_sourceChanged = false;
    // A new result may come from another image; its retry source is set anew.
    m_verticalSource = QPixmap();
    m_recognizer = nullptr;
    resetVerticalState();
    m_originalText = result.text;
    m_text = result.text;

    m_detection = {};
    m_format = Plain;
    m_previewBaseline.clear();
    const quint64 generation = ++m_resultGeneration;
    if (result.blocks.size() >= 2) {
        auto* watcher = new QFutureWatcher<TableDetectionResult>(this);
        connect(watcher, &QFutureWatcher<TableDetectionResult>::finished, this,
                [this, watcher, generation]() {
            watcher->deleteLater();
            applyTableDetectionResult(watcher->future(), generation);
        });
        // Only value-owned OCR data crosses threads. Closing the dialog destroys
        // the watcher without waiting for analysis or accessing this from a worker.
        if (!analysis.isValid()) {
            analysis = QtConcurrent::run([blocks = result.blocks] {
                return TableDetector::detect(blocks);
            });
        }
        watcher->setFuture(analysis);
    }

    emit textChanged();
    emit resultSet();
}

void OCRResultViewModel::applyTableDetectionResult(
    const QFuture<TableDetectionResult>& future, quint64 generation)
{
    if (generation != m_resultGeneration) {
        qDebug() << "OCR table detection: ignoring stale result";
        return;
    }
    try {
        m_detection = future.result();
        if (!m_detection.isTable) {
            qDebug() << "OCR table detection: no table found";
        }
    } catch (...) {
        m_detection = {};
        qWarning() << "OCR table detection failed; plain text remains available";
    }
    emit resultSet();
}

void OCRResultViewModel::setVerticalRetrySource(const QPixmap& source, Recognizer recognizer)
{
    resetVerticalState();
    m_verticalSource = source;
    m_recognizer = std::move(recognizer);
    emit verticalStateChanged();
}

void OCRResultViewModel::resetVerticalState()
{
    const bool wasShowingVertical = m_showingVertical;
    ++m_verticalGeneration;
    if (wasShowingVertical) {
        m_text = m_nativeView.text;
        m_originalText = m_nativeView.original;
    }
    m_nativeView = {};
    m_verticalView = {};
    m_verticalStatus.clear();
    m_hasVerticalResult = false;
    m_showingVertical = false;
    m_verticalInProgress = false;
    emit verticalStateChanged();
    if (wasShowingVertical) {
        emit textChanged();
        emit resultSet();
    }
}

bool OCRResultViewModel::verticalRetryAvailable() const
{
    return !m_verticalSource.isNull() && static_cast<bool>(m_recognizer);
}

bool OCRResultViewModel::verticalRetryInProgress() const { return m_verticalInProgress; }

bool OCRResultViewModel::showingVerticalResult() const { return m_showingVertical; }

QString OCRResultViewModel::verticalStatusText() const { return m_verticalStatus; }

void OCRResultViewModel::retryAsVerticalText()
{
    if (!verticalRetryAvailable() || m_verticalInProgress || m_showingVertical) {
        return;
    }
    if (m_hasVerticalResult) {
        switchView(true);
        return;
    }

    m_verticalInProgress = true;
    m_verticalStatus = tr("Recognizing as vertical text...");
    const quint64 generation = ++m_verticalGeneration;
    emit verticalStateChanged();

    // QPixmap is GUI-thread only; hand the worker a value-owned QImage.
    const QImage source = m_verticalSource.toImage();
    auto* watcher = new QFutureWatcher<VerticalImage>(this);
    connect(watcher, &QFutureWatcher<VerticalImage>::finished, this, [this, watcher, generation]() {
        watcher->deleteLater();
        VerticalImage prepared;
        try {
            prepared = watcher->future().result();
        } catch (...) {
            qWarning() << "OCR vertical retry: preprocessing failed";
        }
        onVerticalImageReady(prepared.image, static_cast<int>(prepared.rejection), generation);
    });
    watcher->setFuture(QtConcurrent::run([source]() {
        const auto normalized = VerticalCJKNormalizer::normalize(source);
        return VerticalImage{normalized.image, normalized.rejection};
    }));
}

void OCRResultViewModel::onVerticalImageReady(const QImage& image, int rejection, quint64 generation)
{
    if (generation != m_verticalGeneration) {
        qDebug() << "OCR vertical retry: ignoring stale preprocessing result";
        return;
    }
    using VerticalCJKNormalizer::Rejection;
    const auto reason = static_cast<Rejection>(rejection);
    if (reason != Rejection::None || image.isNull()) {
        finishVerticalRetry(reason == Rejection::NoForeground || reason == Rejection::InvalidImage
                                ? tr("No text found for vertical retry")
                                : tr("Not a single column of vertical text"));
        return;
    }

    QPointer<OCRResultViewModel> guard(this);
    m_recognizer(image, [guard, generation](const OCRResult& result) {
        if (guard) {
            guard->onVerticalRecognized(result, generation);
        }
    });
}

void OCRResultViewModel::onVerticalRecognized(const OCRResult& result, quint64 generation)
{
    if (generation != m_verticalGeneration) {
        qDebug() << "OCR vertical retry: ignoring stale recognition result";
        return;
    }
    const QString text = result.text.trimmed();
    if (!result.success || text.isEmpty()) {
        finishVerticalRetry(tr("Vertical retry found no text"));
        return;
    }
    m_verticalView = {text, text};
    m_hasVerticalResult = true;
    m_verticalInProgress = false;
    m_verticalStatus.clear();
    switchView(true);
}

void OCRResultViewModel::finishVerticalRetry(const QString& status)
{
    // The native result stays untouched; only the status reports the failure.
    m_verticalInProgress = false;
    m_verticalStatus = status;
    emit verticalStateChanged();
}

void OCRResultViewModel::cancelVerticalRetry()
{
    if (!m_verticalInProgress) {
        return;
    }
    ++m_verticalGeneration;
    finishVerticalRetry(QString());
}

void OCRResultViewModel::showOriginalResult()
{
    if (m_showingVertical) {
        switchView(false);
    }
}

void OCRResultViewModel::switchView(bool vertical)
{
    if (vertical == m_showingVertical) {
        emit verticalStateChanged();
        return;
    }
    // Park the current text, edits included, so switching back restores it.
    resetFormat();
    TextView& outgoing = vertical ? m_nativeView : m_verticalView;
    const TextView& incoming = vertical ? m_verticalView : m_nativeView;
    outgoing = {m_text, m_originalText};
    m_text = incoming.text;
    m_originalText = incoming.original;
    m_showingVertical = vertical;
    m_verticalStatus.clear();
    emit verticalStateChanged();
    emit textChanged();
    emit resultSet(); // TSV belongs to the native geometry only
}

QString OCRResultViewModel::text() const { return m_text; }

void OCRResultViewModel::setText(const QString& text)
{
    if (!readOnlyPreview() && m_text != text) {
        const bool edited = isEdited();
        m_text = text;
        emit textChanged();
        if (edited != isEdited()) emit formatsChanged();
    }
}

bool OCRResultViewModel::invalidateSource()
{
    // Either the visible text or the parked vertical/original view may be edited.
    const auto& parked = m_showingVertical ? m_nativeView : m_verticalView;
    const bool preserve = isEdited() || parked.text != parked.original;
    if (!preserve) {
        auto retry = std::move(m_recognizer);
        setOCRResult({});
        m_recognizer = std::move(retry);
    }
    m_sourceChanged = true;
    emit textChanged();
    return !preserve;
}

void OCRResultViewModel::refreshResult(const OCRResult& result, const QPixmap& source,
                                       QFuture<TableDetectionResult> analysis)
{
    if (isEdited()) return;
    auto retry = std::move(m_recognizer);
    setOCRResult(result, std::move(analysis));
    setVerticalRetrySource(source, std::move(retry));
}

QString OCRResultViewModel::characterCountText() const
{
    if (m_sourceChanged) return tr("Source image changed");
    QTextBoundaryFinder boundaries(QTextBoundaryFinder::Grapheme, m_text);
    qsizetype count = 0;
    while (boundaries.toNextBoundary() > 0) ++count;
    QString countText = (count == 1) ? tr("%1 character").arg(count)
                                     : tr("%1 characters").arg(count);
    if (isEdited())
        countText = tr("%1 (edited)").arg(countText);
    return countText;
}

bool OCRResultViewModel::isEdited() const
{
    return m_text != (m_previewBaseline.isNull() ? m_originalText : m_previewBaseline);
}

bool OCRResultViewModel::hasTsv() const
{
    return !m_showingVertical && !isEdited() && m_detection.isTable && !m_detection.tsv.isEmpty();
}

QVariantList OCRResultViewModel::formats() const
{
    QVariantList items;
    auto add = [&](Format value, const QString& label) {
        items.append(QVariantMap{{"value", int(value)}, {"text", label}});
    };
    add(Plain, tr("Plain text"));
    const bool geometry = !m_showingVertical && !isEdited();
    if ((geometry && !m_detection.layout.isEmpty()) || m_format == Layout)
        add(Layout, tr("Preserve layout"));
    if ((geometry && !m_detection.code.isEmpty()) || m_format == Code)
        add(Code, tr("Code with indentation"));
    if (hasTsv()) {
        add(Tsv, tr("Excel (TSV)"));
        add(Markdown, tr("Markdown table"));
        add(HtmlTable, tr("HTML table"));
    }
    add(Html, tr("HTML text"));
    return items;
}

bool OCRResultViewModel::readOnlyPreview() const
{
    return m_format == Tsv || m_format == Markdown || m_format == HtmlTable;
}

void OCRResultViewModel::resetFormat()
{
    if (!isEdited()) m_text = m_originalText;
    m_previewBaseline.clear();
    m_format = Plain;
}

void OCRResultViewModel::selectFormat(int format)
{
    if (format == m_format) return;
    const auto options = formats();
    if (std::none_of(options.cbegin(), options.cend(), [format](const QVariant& option) {
            return option.toMap().value("value").toInt() == format;
        })) return;
    resetFormat();
    m_format = static_cast<Format>(format);
    switch (m_format) {
    case Plain:
    case Html: break;
    case Layout: m_text = m_previewBaseline = m_detection.layout; break;
    case Code: m_text = m_previewBaseline = m_detection.code; break;
    case Tsv:
    case HtmlTable: m_text = m_previewBaseline = m_detection.tsv; break;
    case Markdown: m_text = m_previewBaseline = m_detection.markdown(); break;
    }
    emit formatsChanged();
    emit textChanged();
}

bool OCRResultViewModel::copyFeedbackActive() const
{
    return m_copyFeedbackActive;
}

void OCRResultViewModel::copyText()
{
    if (m_text.isEmpty())
        return;
    QString html;
    if (m_format == HtmlTable) html = m_detection.html();
    if (m_format == Html) html = "<pre>" + m_text.toHtmlEscaped() + "</pre>";
    copyPayload(m_text, html);
}

void OCRResultViewModel::copyAsTsv()
{
    if (!hasTsv())
        return;
    copyPayload(m_detection.tsv);
}

void OCRResultViewModel::copyPayload(const QString& plain, const QString& html)
{
    ++m_resultGeneration;
    auto* mime = new QMimeData;
    mime->setText(plain);
    if (!html.isEmpty()) mime->setHtml(html);
    QApplication::clipboard()->setMimeData(mime);
    cancelVerticalRetry();
    emit textCopied(plain);

    m_copyFeedbackActive = true;
    emit copyFeedbackActiveChanged();
    emit dialogClosed();
    QTimer::singleShot(1500, this, [this]() {
        m_copyFeedbackActive = false;
        emit copyFeedbackActiveChanged();
    });
}

void OCRResultViewModel::close()
{
    ++m_resultGeneration;
    // A retry finishing after the dialog closed must not touch the result.
    cancelVerticalRetry();
    emit dialogClosed();
}
