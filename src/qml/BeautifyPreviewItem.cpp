#include "qml/BeautifyPreviewItem.h"

#include "beautify/BeautifyRenderer.h"
#include "qml/BeautifyPanelBackend.h"

#include <QPainter>
#include <QPainterPath>

BeautifyPreviewItem::BeautifyPreviewItem(QQuickItem* parent)
    : QQuickPaintedItem(parent)
{
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
    setOpaquePainting(false);
    connect(this, &BeautifyPreviewItem::originalChanged, this, [this] { update(); });
}

QObject* BeautifyPreviewItem::backend() const
{
    return m_backend;
}

void BeautifyPreviewItem::setBackend(QObject* backendObject)
{
    auto* typedBackend = qobject_cast<SnapTray::BeautifyPanelBackend*>(backendObject);
    if (m_backend == typedBackend) {
        return;
    }

    bindBackend(typedBackend);
    emit backendChanged();
    update();
}

void BeautifyPreviewItem::paint(QPainter* painter)
{
    if (!painter) {
        return;
    }

    painter->fillRect(boundingRect(), Qt::transparent);
    if (!m_backend || !m_backend->imageReady() || m_backend->sourcePixmap().isNull()) {
        return;
    }

    if (m_original) {
        const auto& source = m_backend->sourcePixmap();
        const auto size = QSizeF(source.size()).scaled(boundingRect().size(), Qt::KeepAspectRatio);
        QRectF dest({}, size);
        dest.moveCenter(boundingRect().center());
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawPixmap(dest, source, source.rect());
        return;
    }
    BeautifyRenderer::render(
        *painter,
        QRect(QPoint(0, 0), QSize(qMax(1, qRound(width())), qMax(1, qRound(height())))),
        m_backend->sourcePixmap(),
        m_backend->settings(), m_backend->backgroundPreview(), m_backend->originalBackgroundSize());
}

void BeautifyPreviewItem::bindBackend(SnapTray::BeautifyPanelBackend* backend)
{
    if (m_previewConnection) {
        disconnect(m_previewConnection);
    }
    if (m_settingsConnection) {
        disconnect(m_settingsConnection);
    }

    m_backend = backend;
    if (!m_backend) {
        return;
    }

    m_previewConnection = connect(
        m_backend,
        &SnapTray::BeautifyPanelBackend::previewRevisionChanged,
        this,
        [this]() { update(); });
    m_settingsConnection = connect(
        m_backend,
        &SnapTray::BeautifyPanelBackend::settingsStateChanged,
        this,
        [this]() { update(); });
}

BeautifyStyleSample::BeautifyStyleSample(QQuickItem* parent)
    : QQuickPaintedItem(parent)
{
    connect(this, &BeautifyStyleSample::sampleChanged, this, [this] { update(); });
}

void BeautifyStyleSample::paint(QPainter* painter)
{
    if (m_source.isNull() || boundingRect().isEmpty()) return;
    const QSizeF size = QSizeF(m_source.size()).scaled(boundingRect().size(), Qt::KeepAspectRatioByExpanding);
    QRectF target(QPointF(), size);
    target.moveCenter(boundingRect().center());
    QPainterPath clip;
    clip.addRoundedRect(boundingRect(), m_radius, m_radius);
    painter->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    painter->setClipPath(clip);
    painter->drawImage(target, m_source);
}
