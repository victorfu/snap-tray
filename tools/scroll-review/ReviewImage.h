#pragma once

#include "ReviewModel.h"

#include <QPointer>
#include <QQuickPaintedItem>

namespace SnapTray {

// Paint only the visible surface. Never allocate a texture as tall as
// the entire document at the review zoom level.
class ReviewImage : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(ReviewModel* model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QRectF region READ region WRITE setRegion NOTIFY regionChanged)
public:
    using QQuickPaintedItem::QQuickPaintedItem;
    ReviewModel* model() const { return m_model; }
    QRectF region() const { return m_region; }
    void setModel(ReviewModel* model);
    void setRegion(const QRectF& rect);
    void paint(QPainter* painter) override;
signals:
    void modelChanged();
    void regionChanged();
private:
    QPointer<ReviewModel> m_model;
    QRectF m_region;
};

void registerReviewTypes();

} // namespace SnapTray
