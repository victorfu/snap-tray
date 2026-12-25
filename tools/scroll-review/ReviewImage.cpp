#include "ReviewImage.h"

#include <QPainter>
#include <QtQml/qqml.h>

namespace SnapTray {
void registerReviewTypes()
{
    qmlRegisterUncreatableType<ReviewModel>("SnapTray.Review", 1, 0, "ReviewModel", "Created by the review tool");
    qmlRegisterType<ReviewImage>("SnapTray.Review", 1, 0, "ReviewImage");
}

void ReviewImage::setModel(ReviewModel* model)
{
    if (m_model == model) return;
    if (m_model) disconnect(m_model, nullptr, this, nullptr);
    m_model = model;
    if (model) connect(model, &ReviewModel::sourceChanged, this, [this] { update(); });
    update();
    emit modelChanged();
}

void ReviewImage::setRegion(const QRectF& rect)
{
    if (m_region == rect) return;
    m_region = rect;
    update();
    emit regionChanged();
}

void ReviewImage::paint(QPainter* painter)
{
    if (!m_model || m_region.isEmpty()) return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(boundingRect(), m_model->image(), m_region);
}
} // namespace SnapTray
