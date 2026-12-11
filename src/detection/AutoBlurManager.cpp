#include "detection/AutoBlurManager.h"

#include <QtGlobal>

AutoBlurManager::AutoBlurManager(QObject* parent)
    : QObject(parent)
{
    m_options = AutoBlurSettingsManager::instance().load();
}

AutoBlurManager::~AutoBlurManager() = default;

int AutoBlurManager::intensityToBlockSize(int intensity)
{
    // Clamp to valid range
    int clamped = qBound(1, intensity, 100);
    // Map intensity 1-100 -> blockSize 4-24
    // Higher intensity = larger blocks = stronger blur
    // Default intensity 50 -> blockSize 14 (close to legacy hardcoded 12)
    return 4 + (clamped * 20) / 100;
}
