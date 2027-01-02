#pragma once

#include <QImage>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

namespace SnapTray {
class BeautifyPanelBackend;
}

class BeautifyPreviewItem : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool original MEMBER m_original NOTIFY originalChanged)
    Q_PROPERTY(QObject* backend READ backend WRITE setBackend NOTIFY backendChanged)

public:
    explicit BeautifyPreviewItem(QQuickItem* parent = nullptr);

    QObject* backend() const;
    void setBackend(QObject* backendObject);

    void paint(QPainter* painter) override;

signals:
    void originalChanged();
    void backendChanged();

private:
    void bindBackend(SnapTray::BeautifyPanelBackend* backend);

    bool m_original = false;
    QPointer<SnapTray::BeautifyPanelBackend> m_backend;
    QMetaObject::Connection m_previewConnection;
    QMetaObject::Connection m_settingsConnection;
};

// Style diagrams crop the shared thumbnail. Only the main preview renders the output.
class BeautifyStyleSample : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QImage source MEMBER m_source NOTIFY sampleChanged)
    Q_PROPERTY(qreal radius MEMBER m_radius NOTIFY sampleChanged)

public:
    explicit BeautifyStyleSample(QQuickItem* parent = nullptr);
    void paint(QPainter* painter) override;

signals:
    void sampleChanged();

private:
    QImage m_source;
    qreal m_radius = 0;
};
