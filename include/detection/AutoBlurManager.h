#ifndef AUTOBLURMANAGER_H
#define AUTOBLURMANAGER_H

#include "settings/AutoBlurSettingsManager.h"

#include <QObject>

/**
 * @brief Holds the Auto Blur options for one capture surface.
 *
 * Auto Blur finds sensitive text with OCR and CredentialDetector, then hides
 * each region with a MosaicRectAnnotation. Settings are managed via
 * AutoBlurSettingsManager.
 */
class AutoBlurManager : public QObject
{
    Q_OBJECT

public:
    using BlurType = AutoBlurSettingsManager::BlurType;
    using Options = AutoBlurSettingsManager::Options;

    explicit AutoBlurManager(QObject* parent = nullptr);
    ~AutoBlurManager() override;

    Options options() const { return m_options; }
    void setOptions(const Options& options) { m_options = options; }

    /**
     * @brief Convert blur intensity (1-100) to mosaic block size.
     *
     * Maps the abstract intensity setting to a concrete pixel block size
     * for MosaicRectAnnotation. Both RegionSelector and PinWindow should
     * use this to ensure consistent auto-blur appearance.
     *
     * @param intensity Blur intensity from AutoBlurSettingsManager (1-100)
     * @return Block size in pixels (4-24)
     */
    static int intensityToBlockSize(int intensity);

private:
    Options m_options;
};

#endif // AUTOBLURMANAGER_H
