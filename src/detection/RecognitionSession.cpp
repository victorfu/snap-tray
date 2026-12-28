#include "detection/RecognitionSession.h"
#include "detection/LiveTextOverlay.h"
#include "detection/TableDetector.h"
#include "platform/WindowLevel.h"
#include "qml/ToolbarViewModelBase.h"
#include "qml/OCRResultViewModel.h"
#include "qml/QRCodeResultViewModel.h"
#include "qml/QmlToast.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QMenu>
#include <QRegularExpression>
#include <QUrl>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <tuple>
#include <algorithm>
#include <utility>

namespace {
constexpr int kSettleMs = 450;
constexpr int kTimeoutMs = 15000;
// A cold Vision request took over 32 seconds on an M3 Pro (#522).
constexpr int kModelWarmupTimeoutMs = 60000;

// Each editor owns its subscription. Refreshes share the session lanes with
// toolbar suggestions, even when the toolbar itself is hidden.
template<class Editor, class Refresh>
void followEditor(RecognitionSession* session, QWidget* host, Editor* editor, Refresh refresh)
{
    auto* timer = new QTimer(editor);
    timer->setSingleShot(true);
    timer->setInterval(kSettleMs);
    QObject::connect(session, &RecognitionSession::invalidated, timer, [timer, editor] {
        timer->stop();
        if (editor->invalidateSource()) timer->start();
    });
    QObject::connect(timer, &QTimer::timeout, session, [=] {
        if (!host->isVisible() || editor->isEdited()) return;
        if (QApplication::mouseButtons() != Qt::NoButton) {
            timer->start();
            return;
        }
        refresh(QPointer<Editor>(editor));
    });
}

bool needsTextScan(const ToolbarViewModelBase& toolbar)
{
    return toolbar.ocrAvailable()
        && (toolbar.isToolVisible(ToolId::OCR) || toolbar.isToolVisible(ToolId::LiveText));
}
}

bool RecognitionSession::Key::operator==(const Key& other) const
{
    return std::tie(image, revision, nativeRect, languages, radius, rotation, flipX, flipY, sample)
        == std::tie(other.image, other.revision, other.nativeRect, other.languages, other.radius,
                    other.rotation, other.flipX, other.flipY, other.sample);
}

RecognitionSession::RecognitionSession(QWidget* host, KeyReader key, Snapshot snapshot,
                                       OCRRunner text, QRRunner code)
    : QObject(host), m_host(host), m_readKey(std::move(key)), m_snapshot(std::move(snapshot)),
      m_textRunner(std::move(text)), m_codeRunner(std::move(code))
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(kSettleMs);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        if (!m_toolbar || !m_eligible()) return;
        if (QApplication::mouseButtons() != Qt::NoButton) {
            schedule();
            return;
        }
        if (m_codeRunner && m_toolbar->isToolVisible(ToolId::QRCode)) requestCode({});
        if (m_textRunner && needsTextScan(*m_toolbar)) requestText({});
    });
}

void RecognitionSession::attach(ToolbarViewModelBase* toolbar, std::function<bool()> eligible)
{
    m_toolbar = toolbar;
    m_eligible = std::move(eligible);
    connect(toolbar, &ToolbarViewModelBase::visibilityChanged, this, [this] {
        // A replacement scan may be waiting behind an older snapshot. Keep
        // foreground requests even if their toolbar button just disappeared.
        if (m_text.listeners.isEmpty() && !needsTextScan(*m_toolbar)) m_text.pending = false;
        if (m_code.listeners.isEmpty() && !m_toolbar->isToolVisible(ToolId::QRCode)) m_code.pending = false;
        if (m_menu) m_menu->close();
        m_menu.clear();
        m_toolbar->setSuggestedTools({});
        if (m_key && *m_key == m_readKey()) publish();
        schedule();
    });
    connect(toolbar, &ToolbarViewModelBase::suggestionsRequested, this, &RecognitionSession::showMenu);
}

void RecognitionSession::followResult(OCRResultViewModel* editor)
{
    followEditor(this, m_host, editor, [this](QPointer<OCRResultViewModel> target) {
        requestText([this, target](const OCRResult& result, const QPixmap& source) {
            if (!target || source.isNull()) return;
            if (result.success || result.error.isEmpty() || result.error == ocrNoTextDetectedError())
                target->refreshResult(result, source, analysisFor(result));
        });
    });
}

void RecognitionSession::followResult(QRCodeResultViewModel* editor)
{
    followEditor(this, m_host, editor, [this](QPointer<QRCodeResultViewModel> target) {
        requestCode([target](const QRDecodeResult& result, const QPixmap& source) {
            if (target && !target->isEdited() && result.success)
                target->setResult(result.text, result.format, source);
        });
    });
}

void RecognitionSession::schedule()
{
    m_settle.start();
}

void RecognitionSession::invalidate()
{
    m_settle.stop();
    ++m_epoch;
    m_key.reset();
    m_pixels = {};
    m_tsv.clear();
    m_analysis = {};
    auto reset = [](auto& lane) {
        lane.result.reset();
        lane.listeners.clear();
        lane.pending = false;
    };
    reset(m_text);
    reset(m_code);
    if (m_menu) m_menu->close();
    if (m_toolbar) m_toolbar->setSuggestedTools({});
    emit invalidated();
}

bool RecognitionSession::prepare()
{
    const auto key = m_readKey();
    if (m_key && !(*m_key == key)) invalidate();
    if (!m_key) {
        m_pixels = m_snapshot();
        if (m_pixels.isNull()) return false;
        m_key = key;
    }
    return true;
}

template<typename Result, typename Runner>
void RecognitionSession::dispatch(Lane<Result>& lane, const Runner& runner)
{
    if (lane.running) {
        lane.pending = lane.epoch != m_epoch;
        return;
    }
    lane.running = true;
    lane.pending = false;
    const auto serial = ++lane.serial;
    const auto epoch = lane.epoch = m_epoch;
    QPointer<RecognitionSession> guard(this);
    auto finish = [guard, this, &lane, &runner, serial, epoch](const Result& result) {
        if (!guard || !lane.running || lane.serial != serial) return;
        lane.running = false;
        lane.timeout.stop();
        lane.timeout.disconnect(this);
        if (epoch != m_epoch) {
            if (lane.pending) dispatch(lane, runner);
            return;
        }
        if (!m_key || !(*m_key == m_readKey())) {
            invalidate();
            return;
        }
        // A negative scan is reusable. Engine failures remain retryable.
        if (result.success || result.error.isEmpty()) lane.result = result;
        if constexpr (std::is_same_v<Result, OCRResult>) {
            if (result.error == ocrNoTextDetectedError()) lane.result = result;
            if (result.success && result.blocks.size() >= 2) {
                m_analysis = QtConcurrent::run([blocks = result.blocks] {
                    return TableDetector::detect(blocks);
                });
                auto* watcher = new QFutureWatcher<TableDetectionResult>(this);
                connect(watcher, &QFutureWatcher<TableDetectionResult>::finished, this,
                        [this, watcher, epoch] {
                    watcher->deleteLater();
                    if (epoch != m_epoch || watcher->isCanceled()) return;
                    try {
                        m_tsv = watcher->result().tsv;
                    } catch (...) {
                        qWarning() << "OCR layout analysis failed";
                    }
                });
                watcher->setFuture(m_analysis);
            }
        } else {
            if (result.error == QObject::tr("No barcode found in image")) lane.result = result;
        }
        const auto pixels = m_pixels;
        const auto listeners = std::exchange(lane.listeners, {});
        publish();
        for (const auto& done : listeners) {
            if (!guard || epoch != m_epoch) break;
            done(result, pixels);
        }
    };
    lane.timeout.setSingleShot(true);
    connect(&lane.timeout, &QTimer::timeout, this, [finish] {
        Result result;
        result.error = tr("Recognition timed out");
        finish(result);
    }, Qt::SingleShotConnection);
    const bool warmingUp = std::is_same_v<Result, OCRResult>
        && OCRManager::needsModelWarmup(m_key->languages);
    lane.timeout.start(warmingUp ? kModelWarmupTimeoutMs : kTimeoutMs);
    runner(m_pixels, finish);
}

QFuture<TableDetectionResult> RecognitionSession::analysisFor(const OCRResult& result) const
{
    // OCRResult copies share their immutable block storage. A vertical
    // retry or a replacement snapshot must never inherit that geometry.
    if (m_text.result && m_text.result->blocks.constData() == result.blocks.constData())
        return m_analysis;
    return {};
}

void RecognitionSession::startLiveText(QRect area)
{
    if (!m_toolbar || !m_toolbar->ocrAvailable() || !m_textRunner ||
        m_toolbar->activeTool() == static_cast<int>(ToolId::LiveText)) return;
    // Retire a different snapshot before the overlay subscribes to invalidation.
    if (m_key && !(*m_key == m_readKey())) invalidate();
    auto* overlay = new LiveTextOverlay(m_host, m_toolbar, area);
    overlay->start(this);
}

void RecognitionSession::requestText(TextReady done)
{
    if (!m_textRunner || !prepare()) {
        if (done) done({}, {});
        return;
    }
    if (m_text.result) {
        if (done) {
            const auto result = *m_text.result;
            const auto image = m_pixels;
            done(result, image);
        }
        return;
    }
    if (done) m_text.listeners.append(std::move(done));
    dispatch(m_text, m_textRunner);
}

void RecognitionSession::requestCode(CodeReady done)
{
    if (!m_codeRunner || !prepare()) {
        if (done) done({}, {});
        return;
    }
    if (m_code.result) {
        if (done) {
            const auto result = *m_code.result;
            const auto image = m_pixels;
            done(result, image);
        }
        return;
    }
    if (done) m_code.listeners.append(std::move(done));
    dispatch(m_code, m_codeRunner);
}

QList<RecognitionSession::Suggestion> RecognitionSession::classify(
    const QString& text, const QString& tsv, const QString& code)
{
    QList<Suggestion> items;
    static const QRegularExpression email(QStringLiteral(R"(^[^\s@]+@[^\s@]+\.[^\s@]+$)"));
    for (const auto& value : {code.trimmed(), text.trimmed()}) {
        if (value.isEmpty()) continue;
        if (std::any_of(items.cbegin(), items.cend(), [&](const auto& item) {
                return item.value == value;
            })) continue;
        const QUrl url(value, QUrl::StrictMode);
        if (url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() &&
            (url.scheme() == "https" || url.scheme() == "http")) {
            items.append({Action::CopyLink, value});
            items.append({Action::OpenLink, value});
        } else if (!value.contains(QLatin1Char(':')) && email.match(value).hasMatch()) {
            items.append({Action::CopyEmail, value});
        }
    }
    if (!tsv.isEmpty()) items.append({Action::CopyTable, tsv});
    auto addCopy = [&](Action action, const QString& value) {
        if (value.trimmed().isEmpty()) return;
        for (const auto& item : items)
            if (item.value.trimmed() == value.trimmed()) return;
        items.append({action, value});
    };
    addCopy(Action::CopyQR, code);
    addCopy(Action::CopyText, text);
    return items;
}

QList<RecognitionSession::Suggestion> RecognitionSession::suggestions() const
{
    const bool text = m_toolbar && m_toolbar->isToolVisible(ToolId::OCR);
    const bool code = m_toolbar && m_toolbar->isToolVisible(ToolId::QRCode);
    return classify(text && m_text.result && m_text.result->success ? m_text.result->text : QString(),
                    text ? m_tsv : QString(),
                    code && m_code.result && m_code.result->success ? m_code.result->text : QString());
}

void RecognitionSession::publish()
{
    if (!m_toolbar) return;
    QVariantList tools;
    if (m_toolbar->isToolVisible(ToolId::OCR) && m_text.result && m_text.result->success
        && !m_text.result->text.trimmed().isEmpty())
        tools << static_cast<int>(ToolId::OCR);
    if (m_toolbar->isToolVisible(ToolId::QRCode) && m_code.result && m_code.result->success
        && !m_code.result->text.trimmed().isEmpty())
        tools << static_cast<int>(ToolId::QRCode);
    m_toolbar->setSuggestedTools(tools);
}

void RecognitionSession::showMenu()
{
    if (!m_key || !(*m_key == m_readKey()) || !m_eligible()) {
        invalidate();
        schedule();
        return;
    }
    const auto items = suggestions();
    if (items.isEmpty()) return;
    if (m_menu) m_menu->close();
    auto* menu = new QMenu(m_host);
    m_menu = menu;
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    const auto epoch = m_epoch;
    for (const auto& item : items) {
        QString label;
        switch (item.action) {
        case Action::CopyLink: label = tr("Copy link"); break;
        case Action::OpenLink: label = tr("Open %1").arg(QUrl(item.value).host().replace('&', "&&")); break;
        case Action::CopyEmail: label = tr("Copy email address"); break;
        case Action::CopyTable: label = tr("Copy table as TSV"); break;
        case Action::CopyQR: label = tr("Copy QR content"); break;
        case Action::CopyText: label = tr("Copy text"); break;
        }
        if (item.action == Action::CopyLink || item.action == Action::CopyEmail) {
            constexpr int kPreviewWidth = 260;
            QString preview = menu->fontMetrics().elidedText(item.value, Qt::ElideMiddle, kPreviewWidth);
            label += QStringLiteral(" · ") + preview.replace('&', "&&");
        }
        auto* action = menu->addAction(label);
        connect(action, &QAction::triggered, this, [this, epoch, item, menu] {
            if (m_menu != menu) return;
            if (epoch != m_epoch || !m_key || !(*m_key == m_readKey()) || !m_eligible()) return;
            if (item.action == Action::OpenLink) {
                QDesktopServices::openUrl(QUrl(item.value, QUrl::StrictMode));
            } else {
                QApplication::clipboard()->setText(item.value);
                SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Success, tr("Copied"));
            }
        });
    }
    menu->popup(QCursor::pos());
    // Cocoa can reset the menu to the host's level while mapping the popup.
    QTimer::singleShot(0, menu, [menu] {
        if (menu->isVisible()) raiseWindowAboveOverlays(menu);
    });
}
