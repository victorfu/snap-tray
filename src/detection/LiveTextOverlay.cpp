#include "detection/LiveTextOverlay.h"
#include "annotations/AnnotationZOrderCommands.h"
#include "cursor/CursorManager.h"
#include "detection/RecognitionSession.h"
#include "qml/ToolbarViewModelBase.h"
#include "qml/QmlToast.h"

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWindow>

namespace {
constexpr int kLiveText = static_cast<int>(ToolId::LiveText);
// Selected words are tinted so the text stays readable; the hover underline
// is stronger so a single word under the pointer stands out.
constexpr int kSelectionAlpha = 100;
constexpr int kHoverUnderlineAlpha = 200;
}

LiveTextOverlay::LiveTextOverlay(QWidget* host, ToolbarViewModelBase* toolbar, QRect area)
    : QWidget(host), m_toolbar(toolbar), m_previousTool(toolbar->activeTool()), m_followSize(area.isNull())
{
    setGeometry(m_followSize ? host->rect() : area);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    CursorManager::instance().pushCursorForWidget(this, CursorContext::Tool, Qt::BusyCursor);
    setAccessibleName(tr("Select Text in Image"));
    setToolTip(tr("Drag to select text. Press %1 to copy or Esc to exit.")
                   .arg(QKeySequence(QKeySequence::Copy).toString(QKeySequence::NativeText)));
    connect(toolbar, &ToolbarViewModelBase::visibilityChanged, this, [this] {
        if (m_previousTool >= 0 && !m_toolbar->isToolVisible(ToolId(m_previousTool)))
            m_previousTool = -1;
        if (!m_toolbar->isToolVisible(ToolId::LiveText)) dismiss();
    });
    connect(toolbar, &ToolbarViewModelBase::liveTextDismissed, this, &LiveTextOverlay::dismiss);
    connect(toolbar, &ToolbarViewModelBase::liveTextCopyRequested, this, &LiveTextOverlay::copy);
    connect(toolbar, &ToolbarViewModelBase::activeToolChanged, this, [this] {
        if (m_toolbar->activeTool() != kLiveText) dismiss();
    });
}

void LiveTextOverlay::start(RecognitionSession* session)
{
    connect(session, &RecognitionSession::invalidated, this, &LiveTextOverlay::dismiss);
    m_toolbar->setActiveTool(kLiveText);
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
    qApp->installEventFilter(this);
    session->requestText([self = QPointer<LiveTextOverlay>(this)](const OCRResult& result, const QPixmap&) {
        if (!self || self->m_dismissed) return;
        if (result.success) self->m_selection = LiveTextSelection(result.blocks);
        if (!self->m_selection.count()) {
            self->dismiss();
            using Toast = SnapTray::QmlToast;
            // An engine failure (a timeout, a missing language pack) must not
            // read as "this image has no text". Its error text can quote
            // recognized content, so it stays out of the log.
            const bool noText = result.success || result.error.isEmpty() ||
                result.error == ocrNoTextDetectedError();
            if (!noText) qWarning() << "LiveTextOverlay: OCR engine failure";
            Toast::screenToast().showToast(noText ? Toast::Level::Info : Toast::Level::Error,
                noText ? tr("No selectable text found")
                       : QCoreApplication::translate("RegionSelector", "Failed to process selected region"));
            return;
        }
        CursorManager::instance().pushCursorForWidget(self, CursorContext::Tool, Qt::IBeamCursor);
        self->hover(self->hit(self->mapFromGlobal(QCursor::pos())));
    });
}

void LiveTextOverlay::dismiss()
{
    if (m_dismissed) return;
    m_dismissed = true;
    qApp->removeEventFilter(this);
    const bool restoreFocus = hasFocus();
    hide();
    CursorManager::instance().popCursorForWidget(this, CursorContext::Tool);
    if (m_toolbar && m_toolbar->activeTool() == kLiveText)
        m_toolbar->setActiveTool(m_previousTool >= 0 && m_toolbar->isToolVisible(ToolId(m_previousTool))
                                     ? m_previousTool : -1);
    if (restoreFocus && parentWidget()->isVisible()) parentWidget()->setFocus();
    deleteLater();
}

QString LiveTextOverlay::selectedText() const
{
    return m_dismissed ? QString() : m_selection.text(m_anchor, m_cursor);
}

void LiveTextOverlay::copy()
{
    using Toast = SnapTray::QmlToast;
    const auto text = selectedText();
    if (!text.isEmpty()) {
        QApplication::clipboard()->setText(text);
        // Same confirmation as the other copy paths.
        Toast::screenToast().showToast(Toast::Level::Success,
            QCoreApplication::translate("RegionSelector", "Copied %1 characters").arg(text.length()));
        return;
    }
    // Copy is held for text while this tool is active. Say so instead of
    // silently leaving the clipboard as it was.
    Toast::screenToast().showToast(Toast::Level::Info, tr("Select text to copy"));
}

bool LiveTextOverlay::eventFilter(QObject* watched, QEvent* event)
{
    auto* host = parentWidget();
    if (!host) return false;
    if (watched == host) {
        if (event->type() == QEvent::Hide || event->type() == QEvent::Close) {
            dismiss();
            return false;
        }
        // A click outside the selection only leaves text selection. Passing
        // it on would move a selection edge or start an annotation.
        if (event->type() == QEvent::MouseButtonPress) {
            dismiss();
            return true;
        }
        if (m_followSize && event->type() == QEvent::Resize) setGeometry(host->rect());
    }
    if (watched != this && watched != host && watched != host->windowHandle()) return false;
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
    auto* key = static_cast<QKeyEvent*>(event);
    const bool escape = key->key() == Qt::Key_Escape;
    const bool copyText = key->matches(QKeySequence::Copy);
    const bool selectAll = key->matches(QKeySequence::SelectAll);
    // The host retains its annotation selection while Live Text has focus.
    // Swallow edits on both ShortcutOverride and KeyPress, but allow pin zoom.
    const bool editsHost = key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace ||
        key->key() == Qt::Key_Left || key->key() == Qt::Key_Right ||
        key->key() == Qt::Key_Up || key->key() == Qt::Key_Down ||
        key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo) ||
        AnnotationZOrderCommands::moveForKeyEvent(key).has_value();
    if (!escape && !copyText && !selectAll && !editsHost) return false;
    key->accept();
    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) {
        if (escape) dismiss();
        else if (copyText) copy();
        else if (selectAll && m_selection.count()) select(0, m_selection.count() - 1);
    }
    return true;
}

int LiveTextOverlay::hit(QPointF point, bool nearest) const
{
    if (size().isEmpty()) return -1;
    // Both snapshots already include crop, rotation and mirroring. Only
    // the inverse display scale remains, including after a pin zoom.
    return m_selection.hit({point.x() / width(), point.y() / height()}, nearest);
}

void LiveTextOverlay::select(int anchor, int cursor)
{
    if (anchor == m_anchor && cursor == m_cursor) return;
    const auto old = m_highlight;
    m_anchor = anchor;
    m_cursor = cursor;
    m_highlight = m_selection.region(anchor, cursor, size());
    update(old.xored(m_highlight));
}

void LiveTextOverlay::hover(int word)
{
    if (word == m_hover) return;
    update(m_selection.region(m_hover, m_hover, size()) + m_selection.region(word, word, size()));
    m_hover = word;
}

void LiveTextOverlay::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) return;
    const int word = hit(event->position());
    m_dragging = word >= 0;
    hover(-1);
    select(word, word);
}

void LiveTextOverlay::mouseDoubleClickEvent(QMouseEvent* event)
{
    mousePressEvent(event);
}

void LiveTextOverlay::mouseMoveEvent(QMouseEvent* event)
{
    if (m_dragging) select(m_anchor, hit(event->position(), true));
    else hover(hit(event->position()));
}

void LiveTextOverlay::mouseReleaseEvent(QMouseEvent* event)
{
    if (!m_dragging || event->button() != Qt::LeftButton) return;
    select(m_anchor, hit(event->position(), true));
    m_dragging = false;
}

void LiveTextOverlay::leaveEvent(QEvent*)
{
    hover(-1);
}

void LiveTextOverlay::resizeEvent(QResizeEvent*)
{
    m_highlight = m_selection.region(m_anchor, m_cursor, size());
    update();
}

void LiveTextOverlay::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    QColor accent = palette().highlight().color();
    accent.setAlpha(kSelectionAlpha);
    for (const auto& rect : m_highlight) painter.fillRect(rect, accent);
    if (m_hover >= 0) {
        accent.setAlpha(kHoverUnderlineAlpha);
        const auto word = m_selection.region(m_hover, m_hover, size()).boundingRect();
        painter.setPen(accent);
        painter.drawLine(word.bottomLeft(), word.bottomRight());
    }
}
