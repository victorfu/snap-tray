#pragma once

#include <QSettings>
#include <QString>
#include <QVariant>
#include "settings/Settings.h"

class ScopedWidthSettings final
{
public:
    ScopedWidthSettings()
        : m_settings(SnapTray::getSettings())
        , m_hadStrokeWidth(m_settings.contains(QStringLiteral("annotationWidth")))
        , m_strokeWidth(m_settings.value(QStringLiteral("annotationWidth")))
        , m_hadMosaicWidth(m_settings.contains(QStringLiteral("mosaicBrushSize")))
        , m_mosaicWidth(m_settings.value(QStringLiteral("mosaicBrushSize")))
    {
    }

    ~ScopedWidthSettings()
    {
        restore(QStringLiteral("annotationWidth"), m_hadStrokeWidth, m_strokeWidth);
        restore(QStringLiteral("mosaicBrushSize"), m_hadMosaicWidth, m_mosaicWidth);
        m_settings.sync();
    }

private:
    void restore(const QString& key, bool existed, const QVariant& value)
    {
        if (existed) {
            m_settings.setValue(key, value);
        }
        else {
            m_settings.remove(key);
        }
    }

    QSettings m_settings;
    bool m_hadStrokeWidth;
    QVariant m_strokeWidth;
    bool m_hadMosaicWidth;
    QVariant m_mosaicWidth;
};
