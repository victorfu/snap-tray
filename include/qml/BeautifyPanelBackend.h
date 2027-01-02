#pragma once

#include "beautify/BeautifySettings.h"
#include "beautify/FrameStyle.h"

#include <optional>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QVariantList>

class QTimer;
class QFileSystemWatcher;

namespace SnapTray {

class BeautifyPanelBackend : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool canUndoLook READ canUndoLook NOTIFY lookHistoryChanged)
    Q_PROPERTY(bool canRedoLook READ canRedoLook NOTIFY lookHistoryChanged)
    Q_PROPERTY(int backgroundType READ backgroundType WRITE setBackgroundType NOTIFY settingsStateChanged)
    Q_PROPERTY(int alignment READ alignment WRITE setAlignment NOTIFY settingsStateChanged)
    Q_PROPERTY(bool imageBackground READ imageBackground NOTIFY settingsStateChanged)
    Q_PROPERTY(bool colorBackground READ colorBackground NOTIFY settingsStateChanged)
    Q_PROPERTY(bool replacingImage READ replacingImage NOTIFY settingsStateChanged)
    Q_PROPERTY(bool historySnapshot READ historySnapshot NOTIFY settingsStateChanged)
    Q_PROPERTY(bool canSaveStyle READ canSaveStyle NOTIFY settingsStateChanged)
    Q_PROPERTY(QImage styleSample READ styleSample NOTIFY sampleChanged)
    Q_PROPERTY(QString outputSize READ outputSize NOTIFY previewRevisionChanged)
    Q_PROPERTY(bool imageReady READ imageReady NOTIFY settingsStateChanged)
    Q_PROPERTY(QString imageStatus READ imageStatus NOTIFY settingsStateChanged)
    Q_PROPERTY(QColor primaryColor READ primaryColor NOTIFY settingsStateChanged)
    Q_PROPERTY(QColor secondaryColor READ secondaryColor NOTIFY settingsStateChanged)
    Q_PROPERTY(bool secondaryColorVisible READ secondaryColorVisible NOTIFY settingsStateChanged)
    Q_PROPERTY(int padding READ padding WRITE setPadding NOTIFY settingsStateChanged)
    Q_PROPERTY(int cornerRadius READ cornerRadius WRITE setCornerRadius NOTIFY settingsStateChanged)
    Q_PROPERTY(int aspectRatio READ aspectRatio WRITE setAspectRatio NOTIFY settingsStateChanged)
    Q_PROPERTY(bool shadowEnabled READ shadowEnabled WRITE setShadowEnabled NOTIFY settingsStateChanged)
    Q_PROPERTY(int shadowBlur READ shadowBlur WRITE setShadowBlur NOTIFY settingsStateChanged)
    Q_PROPERTY(bool borderEnabled READ borderEnabled WRITE setBorderEnabled NOTIFY settingsStateChanged)
    Q_PROPERTY(QVariantList presetModel READ presetModel NOTIFY presetModelChanged)
    Q_PROPERTY(QVariantList styleModel READ styleModel CONSTANT)
    // Index of the style/background preset matching the current settings, or -1.
    Q_PROPERTY(int currentStyle READ currentStyle NOTIFY settingsStateChanged)
    Q_PROPERTY(int currentPreset READ currentPreset NOTIFY settingsStateChanged)
    // Saved styles (#227), shared with the recording frame (#269). Here they
    // keep fixed pixel sizes; the recording frame scales them with the video.
    Q_PROPERTY(QVariantList customStyleModel READ customStyleModel NOTIFY customStylesChanged)
    Q_PROPERTY(int currentCustomStyle READ currentCustomStyle NOTIFY customStyleStateChanged)
    Q_PROPERTY(bool customStylesFull READ customStylesFull NOTIFY customStylesChanged)
    Q_PROPERTY(int maxCustomStyles READ maxCustomStyles CONSTANT)
    Q_PROPERTY(QVariantList backgroundTypeModel READ backgroundTypeModel CONSTANT)
    Q_PROPERTY(QVariantList aspectRatioModel READ aspectRatioModel CONSTANT)
    Q_PROPERTY(int previewRevision READ previewRevision NOTIFY previewRevisionChanged)

public:
    explicit BeautifyPanelBackend(QObject* parent = nullptr, bool previewActive = true);
    void setPreviewActive(bool active);
    ~BeautifyPanelBackend() override;

    void setSourcePixmap(const QPixmap& pixmap);
    // For the preview only: a large screenshot is reduced, keeping its logical size.
    const QPixmap& sourcePixmap() const { return m_sourcePixmap; }

    BeautifySettings settings() const { return m_settings; }
    BeautifySettings draftSettings() const;
    void setSettings(const BeautifySettings& settings);
    void adoptPreview(const BeautifyPanelBackend& editor);

    int backgroundType() const;
    void setBackgroundType(int type);

    int alignment() const { return int(m_settings.alignment); }
    void setAlignment(int anchor);
    bool canUndoLook() const { return m_historyIndex > 0; }
    bool canRedoLook() const { return m_historyIndex >= 0 && m_historyIndex + 1 < m_looks.size(); }
    Q_INVOKABLE void beginLookHistory();
    Q_INVOKABLE void stepLook(int direction);
    Q_INVOKABLE void resetLook();
    Q_INVOKABLE void pickBackgroundImage();
    bool imageBackground() const { return m_settings.backgroundType == BeautifyBackgroundType::Image; }
    bool colorBackground() const { return !imageBackground() && m_settings.backgroundType != BeautifyBackgroundType::Transparent; }
    bool imageReady() const;
    bool historySnapshot() const { return imageBackground() && !m_settings.historyBackgroundPath.isEmpty(); }
    bool replacingImage() const { return m_originalLook.has_value(); }
    bool canSaveStyle() const;
    QImage styleSample() const { return m_sample; }
    QString outputSize() const;
    void previewFile(const BeautifySettings& look);
    Q_INVOKABLE void finishReplacement(bool accept);
    QString imageStatus() const;
    QSize originalBackgroundSize() const { return m_originalBackgroundSize; }
    const QImage& backgroundPreview() const { return m_backgroundPreview; }

    QColor primaryColor() const;
    QColor secondaryColor() const;
    bool secondaryColorVisible() const;

    int padding() const { return m_settings.padding; }
    void setPadding(int padding);

    int cornerRadius() const { return m_settings.cornerRadius; }
    void setCornerRadius(int radius);

    int aspectRatio() const;
    void setAspectRatio(int ratio);

    bool shadowEnabled() const { return m_settings.shadowEnabled; }
    void setShadowEnabled(bool enabled);

    int shadowBlur() const { return m_settings.shadowBlur; }
    void setShadowBlur(int blur);

    bool borderEnabled() const { return m_settings.borderEnabled; }
    void setBorderEnabled(bool enabled);

    QVariantList presetModel() const { return m_presetModel; }
    QVariantList styleModel() const;
    int currentStyle() const;
    int currentPreset() const;
    QVariantList customStyleModel() const;
    int currentCustomStyle() const;
    bool customStylesFull() const;
    int maxCustomStyles() const;
    QVariantList backgroundTypeModel() const;
    QVariantList aspectRatioModel() const;
    int previewRevision() const { return m_previewRevision; }

    Q_INVOKABLE void applyPreset(int index);
    Q_INVOKABLE void applyStyle(int index);
    Q_INVOKABLE QString suggestedCustomStyleName() const;
    Q_INVOKABLE bool beginStyleUpdate(const QString& name);
    Q_INVOKABLE bool confirmStyleUpdate();
    Q_INVOKABLE void cancelStyleUpdate() { m_updateName.clear(); }
    Q_INVOKABLE bool saveCustomStyle(const QString& name);
    Q_INVOKABLE void applyCustomStyle(int index);
    Q_INVOKABLE void deleteCustomStyle(int index);
    // Renames a saved style; refused for an empty name or one another saved
    // style already uses (any case).
    Q_INVOKABLE bool renameCustomStyle(int index, const QString& name);
    Q_INVOKABLE bool customStyleNameTaken(const QString& name, int exceptIndex = -1) const;
    Q_INVOKABLE void pickPrimaryColor();
    Q_INVOKABLE void pickSecondaryColor();
    Q_INVOKABLE void requestCopy();
    Q_INVOKABLE void requestSave();
    // Opens the Export dialog (size, format, quality) for the beautified image.
    Q_INVOKABLE void requestExport();
    Q_INVOKABLE void requestClose();

signals:
    void lookHistoryChanged();
    void sampleChanged();
    void settingsStateChanged();
    void presetModelChanged();
    void customStylesChanged();
    void customStyleStateChanged();
    void previewRevisionChanged();
    void copyRequested(const BeautifySettings& settings);
    void saveRequested(const BeautifySettings& settings);
    void exportRequested(const BeautifySettings& settings);
    void closeRequested();

private:
    QList<BeautifySettings> m_looks;
    int m_historyIndex = -1;
    bool m_restoringLook = false;
    void reloadBackground();
    void startBackgroundLoad();
    void rebuildPresetModel();
    void schedulePreviewUpdate();
    void commitSettingsChange();

    // A saved style in the panel's fixed pixels, within its ranges.
    BeautifySettings settingsFor(const SnapTray::FrameStyle& style) const;

    FrameStyle currentFrame() const;
    QString m_updateName;
    quint64 m_updateRevision = 0;
    quint64 m_updateImageRevision = 0;
    std::optional<BeautifySettings> m_originalLook;
    BeautifySettings m_settings;
    QImage m_sample;
    qint64 m_sourceCacheKey = 0;
    QPixmap m_sourcePixmap;
    QImage m_backgroundPreview;
    QSize m_originalBackgroundSize;
    QByteArray m_historyBackground; // owned copy of a reopened entry's asset
    QFileSystemWatcher* m_imageWatcher;
    quint64 m_imageRevision = 0;
    bool m_imageLoading = false;
    bool m_previewActive;
    QVariantList m_presetModel;
    QTimer* m_previewTimer = nullptr;
    int m_previewRevision = 0;
};

} // namespace SnapTray
