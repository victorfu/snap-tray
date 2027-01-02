#pragma once

#include "recording/PreviewEditHistory.h"
#include "recording/CursorEffects.h"
#include "recording/Mp4ExportOptions.h"
#include "recording/AnimatedExportOptions.h"
#include "recording/RecordingProject.h"
#include "recording/RecordingFileUtils.h"
#include <QUuid>
#include "video/Mp4VideoSamples.h"
#include "video/IVideoTranscoder.h"
#include "encoding/EncoderFactory.h"
#include "utils/VideoCropGeometry.h"
#include "recording/WindowTimeline.h"
#include <QObject>
#include <QPointer>
#include <QFutureWatcher>
#include <QTemporaryDir>
#include <QTimer>
#include <QString>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QColor>
#include <QImage>
#include <QUrl>
#include <QVariantList>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QQuickView;
class VideoPlaybackItem;
class QEvent;
class IVideoTranscoder;
class tst_RecordingPreviewExport;

/**
 * @brief C++ backend for the QML Recording Preview window.
 *
 * Manages the QQuickView lifecycle, exposes video/trim/format state
 * to QML, and handles save/discard/trim/format-conversion logic.
 *
 * The signal interface preserves the same flow as the old preview window:
 * notify caller to save/discard, then report closed(saved).
 *
 * Usage:
 *   auto* backend = new RecordingPreviewBackend(videoPath, this);
 *   backend->setDefaultOutputFormat(OutputFormat::MP4);
 *   connect(backend, &RecordingPreviewBackend::saveRequested, ...);
 *   connect(backend, &RecordingPreviewBackend::discardRequested, ...);
 *   connect(backend, &RecordingPreviewBackend::closed, ...);
 *   backend->show();
 */
class RecordingPreviewBackend : public QObject
{
    Q_OBJECT

    // Video state
    Q_PROPERTY(QString videoPath READ videoPath CONSTANT)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(bool isPlaying READ isPlaying NOTIFY stateChanged)

    // Trim state
    Q_PROPERTY(qint64 trimStart READ trimStart WRITE setTrimStart NOTIFY trimRangeChanged)
    Q_PROPERTY(qint64 trimEnd READ trimEnd WRITE setTrimEnd NOTIFY trimRangeChanged)
    Q_PROPERTY(bool hasTrim READ hasTrim NOTIFY trimRangeChanged)
    // The exported length: changes with the trim, the cut parts and speeds,
    // and the recording's length (PR #199 review).
    Q_PROPERTY(qint64 trimmedDuration READ trimmedDuration NOTIFY outputDurationChanged)

    // Crop (video pixels; empty = no crop)
    Q_PROPERTY(QRect cropRect READ cropRect NOTIFY cropRectChanged)
    Q_PROPERTY(bool hasCrop READ hasCrop NOTIFY cropRectChanged)
    Q_PROPERTY(QSize videoSize READ videoSize NOTIFY videoSizeChanged)
    // Smallest side a committed crop can have, so the editor never offers less.
    Q_PROPERTY(int minCropSide READ minCropSide CONSTANT)
    // Where the top-level windows were while recording (from the sidecar), for snapping.
    Q_PROPERTY(bool hasWindowTimeline READ hasWindowTimeline NOTIFY windowTimelineChanged)

    // Format
    Q_PROPERTY(int selectedFormat READ selectedFormat WRITE setSelectedFormat NOTIFY formatChanged)

    // Processing progress
    Q_PROPERTY(bool isProcessing READ isProcessing NOTIFY processingChanged)
    Q_PROPERTY(bool canCancelExport READ canCancelExport NOTIFY processingChanged)
    Q_PROPERTY(int processProgress READ processProgress NOTIFY processProgressChanged)
    Q_PROPERTY(QString processStatus READ processStatus NOTIFY processStatusChanged)
    // No trustworthy total for this phase (finishing or saving the file):
    // show an indeterminate indicator instead of a percentage.
    Q_PROPERTY(bool processIndeterminate READ processIndeterminate NOTIFY processProgressChanged)
    // Closing the preview or quitting from the tray asks whether to keep exporting.
    Q_PROPERTY(bool exportCloseQuestionPending READ exportCloseQuestionPending NOTIFY exportCloseQuestionChanged)
    // The last export or save failed; Save can be tried again.
    Q_PROPERTY(bool canRetryPreviewAudio READ canRetryPreviewAudio NOTIFY errorMessageChanged)
    Q_PROPERTY(bool canRetryDraft READ canRetryDraft NOTIFY errorMessageChanged)
    Q_PROPERTY(bool canRetrySave READ canRetrySave NOTIFY errorMessageChanged)

    // Error state
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)

    // Crop aspect preset: 0 free, 1 original, 2 16:9, 3 4:3, 4 1:1, 5 9:16.
    Q_PROPERTY(int cropAspectIndex READ cropAspectIndex WRITE setCropAspectIndex NOTIFY cropAspectChanged)
    // Width / height of the locked aspect in video pixels; 0 when free.
    Q_PROPERTY(qreal cropAspectRatio READ cropAspectRatio NOTIFY cropAspectChanged)

    // Session undo/redo over applied crop and trim edits.
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY editHistoryChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY editHistoryChanged)
    Q_PROPERTY(bool hasEdits READ hasEdits NOTIFY editHistoryChanged)

    // Pointer effects (#160), drawn the same way by the preview and exports.
    Q_PROPERTY(QString pointerState READ pointerState NOTIFY cursorEffectsChanged)
    Q_PROPERTY(QString exportDirectory READ exportDirectory NOTIFY projectChanged)
    Q_PROPERTY(bool canRetryCleanup READ canRetryCleanup NOTIFY errorMessageChanged)
    Q_PROPERTY(bool hasPointerData READ hasPointerData NOTIFY cursorEffectsChanged)
    Q_PROPERTY(bool cursorEffectsAvailable READ cursorEffectsAvailable NOTIFY cursorEffectsChanged)
    Q_PROPERTY(bool clickEffectsAvailable READ clickEffectsAvailable NOTIFY cursorEffectsChanged)
    Q_PROPERTY(bool cursorEffectsActive READ cursorEffectsActive NOTIFY cursorEffectsChanged)
    Q_PROPERTY(bool showCursor READ showCursor WRITE setShowCursor NOTIFY cursorEffectsChanged)
    Q_PROPERTY(qreal cursorScale READ cursorScale WRITE setCursorScale NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int cursorSmoothing READ cursorSmoothing WRITE setCursorSmoothing NOTIFY cursorEffectsChanged)
    Q_PROPERTY(bool loopBack READ loopBack WRITE setLoopBack NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int pointerStyle READ pointerStyle WRITE setPointerStyle NOTIFY cursorEffectsChanged)
    Q_PROPERTY(bool steadyPointerShape READ steadyPointerShape WRITE setSteadyPointerShape NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int straightenPointerPath READ straightenPointerPath WRITE setStraightenPointerPath NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int clickStyle READ clickStyle WRITE setClickStyle NOTIFY cursorEffectsChanged)
    Q_PROPERTY(QColor clickColor READ clickColor WRITE setClickColor NOTIFY cursorEffectsChanged)
    Q_PROPERTY(QColor rightClickColor READ rightClickColor WRITE setRightClickColor NOTIFY cursorEffectsChanged)
    Q_PROPERTY(bool separateRightClickColor READ separateRightClickColor WRITE setSeparateRightClickColor NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int pressBounce READ pressBounce WRITE setPressBounce NOTIFY cursorEffectsChanged)
    // #186: idle hiding and "still end" in ms (0 = off), motion blur level,
    // and the time ranges without a pointer.
    Q_PROPERTY(int cursorIdleHide READ cursorIdleHide WRITE setCursorIdleHide NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int cursorMotionBlur READ cursorMotionBlur WRITE setCursorMotionBlur NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int cursorStillEnd READ cursorStillEnd WRITE setCursorStillEnd NOTIFY cursorEffectsChanged)
    Q_PROPERTY(QVariantList pointerHiddenRanges READ pointerHiddenRanges NOTIFY cursorEffectsChanged)
    Q_PROPERTY(int selectedPointerHide READ selectedPointerHide WRITE setSelectedPointerHide
                   NOTIFY selectedPointerHideChanged)

    // Zoom and pan (#161).
    Q_PROPERTY(bool zoomAvailable READ zoomAvailable NOTIFY zoomChanged)
    Q_PROPERTY(QString autoZoomResult READ autoZoomResult NOTIFY zoomChanged)
    Q_PROPERTY(int automaticZoomCount READ automaticZoomCount NOTIFY zoomChanged)
    Q_PROPERTY(bool autoZoomAvailable READ autoZoomAvailable NOTIFY zoomChanged)
    Q_PROPERTY(bool zoomEnabled READ zoomEnabled WRITE setZoomEnabled NOTIFY zoomChanged)
    Q_PROPERTY(int cameraMotionBlur READ cameraMotionBlur WRITE setCameraMotionBlur NOTIFY zoomChanged)
    Q_PROPERTY(bool zoomReduceMotion READ zoomReduceMotion WRITE setZoomReduceMotion NOTIFY zoomChanged)
    Q_PROPERTY(QVariantList zoomSegments READ zoomSegments NOTIFY zoomChanged)
    Q_PROPERTY(int selectedZoom READ selectedZoom WRITE setSelectedZoom NOTIFY selectedZoomChanged)

    // Masks (#162).
    Q_PROPERTY(bool masksAvailable READ masksAvailable NOTIFY masksChanged)
    Q_PROPERTY(QVariantList masks READ masks NOTIFY masksChanged)
    Q_PROPERTY(int selectedMask READ selectedMask WRITE setSelectedMask NOTIFY selectedMaskChanged)

    // Editable projects (#191): this preview edits a kept project.
    Q_PROPERTY(bool isProject READ isProject NOTIFY projectChanged)
    Q_PROPERTY(bool keepsProject READ keepsProject NOTIFY projectChanged)
    // Edits not applied yet (an opened project's, the area chosen before
    // recording): no Save until they are.
    Q_PROPERTY(bool projectLoading READ projectLoading NOTIFY projectChanged)

    // Separate microphone and system audio tracks (#189).
    Q_PROPERTY(bool hasSeparateTracks READ hasSeparateTracks CONSTANT)
    Q_PROPERTY(bool audioMixAvailable READ audioMixAvailable NOTIFY audioMixChanged)
    Q_PROPERTY(qreal microphoneGainDb READ microphoneGainDb WRITE setMicrophoneGainDb NOTIFY audioMixChanged)
    Q_PROPERTY(qreal systemAudioGainDb READ systemAudioGainDb WRITE setSystemAudioGainDb NOTIFY audioMixChanged)
    Q_PROPERTY(bool microphoneMuted READ microphoneMuted WRITE setMicrophoneMuted NOTIFY audioMixChanged)
    Q_PROPERTY(bool systemAudioMuted READ systemAudioMuted WRITE setSystemAudioMuted NOTIFY audioMixChanged)
    Q_PROPERTY(bool microphoneNoiseReduction READ microphoneNoiseReduction WRITE setMicrophoneNoiseReduction
                   NOTIFY audioMixChanged)

    Q_PROPERTY(QVariantList shapes READ shapes NOTIFY shapesChanged)
    Q_PROPERTY(int selectedShape READ selectedShape WRITE setSelectedShape NOTIFY selectedShapeChanged)
    Q_PROPERTY(bool audioClipsAvailable READ audioClipsAvailable NOTIFY formatChanged)
    Q_PROPERTY(QVariantList audioClips READ audioClips NOTIFY audioClipsChanged)
    Q_PROPERTY(int selectedAudioClip READ selectedAudioClip WRITE setSelectedAudioClip NOTIFY selectedAudioClipChanged)
    Q_PROPERTY(bool importingAudio READ importingAudio NOTIFY processingChanged)
    // Text and image overlays (#188): [{kind, start, end, text, size, color,
    // background, align, opacity}], enums in OverlaySegment order.
    Q_PROPERTY(bool overlaysAvailable READ overlaysAvailable NOTIFY overlaysChanged)
    Q_PROPERTY(QVariantList overlays READ overlays NOTIFY overlaysChanged)
    Q_PROPERTY(int selectedOverlay READ selectedOverlay WRITE setSelectedOverlay NOTIFY selectedOverlayChanged)

    // Shortcut hints (#187), from the key sidecar; enums in KeyOverlaySettings order.
    Q_PROPERTY(bool hasKeyData READ hasKeyData CONSTANT)
    Q_PROPERTY(bool keyOverlayAvailable READ keyOverlayAvailable NOTIFY keyOverlayChanged)
    Q_PROPERTY(bool keyOverlayEnabled READ keyOverlayEnabled WRITE setKeyOverlayEnabled NOTIFY keyOverlayChanged)
    Q_PROPERTY(int keyOverlayPosition READ keyOverlayPosition WRITE setKeyOverlayPosition NOTIFY keyOverlayChanged)
    Q_PROPERTY(int keyOverlaySize READ keyOverlaySize WRITE setKeyOverlaySize NOTIFY keyOverlayChanged)
    Q_PROPERTY(int keyOverlayStyle READ keyOverlayStyle WRITE setKeyOverlayStyle NOTIFY keyOverlayChanged)
    Q_PROPERTY(int keyOverlayDisplayMs READ keyOverlayDisplayMs WRITE setKeyOverlayDisplayMs NOTIFY keyOverlayChanged)
    Q_PROPERTY(int recordedKeyCount READ recordedKeyCount CONSTANT)

    // Cuts and speed changes (#185): the parts between split points, in source
    // time, each {start, end, deleted, speed}; and the exported length.
    Q_PROPERTY(QVariantList timelineParts READ timelineParts NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList timelineSplits READ timelineSplits NOTIFY timelineChanged)
    Q_PROPERTY(bool hasTimelineEdits READ hasTimelineEdits NOTIFY timelineChanged)
    Q_PROPERTY(bool timelineEditsAvailable READ timelineEditsAvailable NOTIFY timelineChanged)
    Q_PROPERTY(qint64 outputDuration READ outputDuration NOTIFY outputDurationChanged)

    // The frame around the export (#184): enum values in RecordingAppearance order.
    Q_PROPERTY(bool appearanceAvailable READ appearanceAvailable NOTIFY appearanceChanged)
    Q_PROPERTY(bool appearanceActive READ appearanceActive NOTIFY appearanceChanged)
    Q_PROPERTY(bool appearanceEnabled READ appearanceEnabled WRITE setAppearanceEnabled NOTIFY appearanceChanged)
    Q_PROPERTY(int appearanceBackground READ appearanceBackground WRITE setAppearanceBackground NOTIFY appearanceChanged)
    Q_PROPERTY(int appearanceGradientPreset READ appearanceGradientPreset WRITE setAppearanceGradientPreset
                   NOTIFY appearanceChanged)
    Q_PROPERTY(QColor appearanceSolidColor READ appearanceSolidColor WRITE setAppearanceSolidColor
                   NOTIFY appearanceChanged)
    Q_PROPERTY(QString appearanceImagePath READ appearanceImagePath NOTIFY appearanceChanged)
    // The same file as a URL and a name, for the thumbnail (any file name, UNC paths too).
    Q_PROPERTY(QUrl appearanceImageUrl READ appearanceImageUrl NOTIFY appearanceChanged)
    Q_PROPERTY(QString appearanceImageName READ appearanceImageName NOTIFY appearanceChanged)
    Q_PROPERTY(int appearancePadding READ appearancePadding WRITE setAppearancePadding NOTIFY appearanceChanged)
    Q_PROPERTY(int appearanceCorners READ appearanceCorners WRITE setAppearanceCorners NOTIFY appearanceChanged)
    Q_PROPERTY(bool appearanceShadow READ appearanceShadow WRITE setAppearanceShadow NOTIFY appearanceChanged)
    Q_PROPERTY(bool appearanceBorder READ appearanceBorder WRITE setAppearanceBorder NOTIFY appearanceChanged)
    Q_PROPERTY(int appearanceAspectRatio READ appearanceAspectRatio WRITE setAppearanceAspectRatio
                   NOTIFY appearanceChanged)
    // [{start, end}] colours of the gradient presets, for swatches.
    Q_PROPERTY(QVariantList appearanceGradients READ appearanceGradients CONSTANT)
    // A gradient from a saved style that is not a preset (gradientPreset -1).
    Q_PROPERTY(QColor appearanceGradientStart READ appearanceGradientStart NOTIFY appearanceChanged)
    Q_PROPERTY(QColor appearanceGradientEnd READ appearanceGradientEnd NOTIFY appearanceChanged)
    // Saved styles shared with screenshot Beautify (#269): [{name, startColor, endColor}].
    Q_PROPERTY(QVariantList frameStyleModel READ frameStyleModel NOTIFY frameStylesChanged)
    // The saved style the frame matches, or -1.
    Q_PROPERTY(int currentFrameStyle READ currentFrameStyle NOTIFY frameStyleStateChanged)
    Q_PROPERTY(bool frameStylesFull READ frameStylesFull NOTIFY frameStylesChanged)
    Q_PROPERTY(int maxFrameStyles READ maxFrameStyles CONSTANT)

    // GIF/WebP export options.
    Q_PROPERTY(QVariantMap animatedOptions READ animatedOptions NOTIFY animatedOptionsChanged)
    Q_PROPERTY(QString animatedSizeText READ animatedSizeText NOTIFY animatedOptionsChanged)
    // MP4 export options (#190): enum values in Mp4ExportOptions order.
    Q_PROPERTY(int mp4Resolution READ mp4Resolution WRITE setMp4Resolution NOTIFY mp4OptionsChanged)
    Q_PROPERTY(int mp4CustomWidth READ mp4CustomWidth WRITE setMp4CustomWidth NOTIFY mp4OptionsChanged)
    Q_PROPERTY(int mp4FrameRate READ mp4FrameRate WRITE setMp4FrameRate NOTIFY mp4OptionsChanged)
    Q_PROPERTY(int mp4Quality READ mp4Quality WRITE setMp4Quality NOTIFY mp4OptionsChanged)
    Q_PROPERTY(int mp4Codec READ mp4Codec WRITE setMp4Codec NOTIFY mp4OptionsChanged)
    // What this system's MP4 export can change: size and frame rate, HEVC.
    Q_PROPERTY(bool mp4OutputOptionsAvailable READ mp4OutputOptionsAvailable NOTIFY mp4OptionsChanged)
    Q_PROPERTY(bool hevcCheckFailed READ hevcCheckFailed NOTIFY mp4CapabilitiesChanged)
    Q_PROPERTY(bool mp4HevcAvailable READ mp4HevcAvailable NOTIFY mp4CapabilitiesChanged)
    Q_PROPERTY(bool mp4OptionsActive READ mp4OptionsActive NOTIFY mp4EstimateChanged)
    Q_PROPERTY(QSize mp4OutputSize READ mp4OutputSize NOTIFY mp4EstimateChanged)
    // The saved picture for the chosen format: crop, frame padding and, for
    // MP4, its Size option (#210).
    Q_PROPERTY(QSize exportSize READ exportSize NOTIFY exportSizeChanged)
    Q_PROPERTY(int mp4OutputFrameRate READ mp4OutputFrameRate NOTIFY mp4EstimateChanged)
    Q_PROPERTY(int mp4SourceFrameRate READ mp4SourceFrameRate NOTIFY mp4EstimateChanged)
    Q_PROPERTY(qint64 mp4EstimatedBytes READ mp4EstimatedBytes NOTIFY mp4EstimateChanged)
    Q_PROPERTY(QString mp4EstimateText READ mp4EstimateText NOTIFY mp4EstimateChanged)

    // True while the "discard this recording?" confirmation is shown.
    Q_PROPERTY(bool discardConfirmationPending READ discardConfirmationPending NOTIFY discardConfirmationChanged)

public:
    enum OutputFormat {
        MP4  = 0,
        GIF  = 1,
        WebP = 2
    };
    Q_ENUM(OutputFormat)

    // A recording made at the selected quality (not as a high-quality
    // intermediate) is saved as recorded when unedited; this overload treats
    // the recording as an intermediate.
    explicit RecordingPreviewBackend(const QString &videoPath, QObject *parent = nullptr);
    RecordingPreviewBackend(const QString &videoPath, bool recordedAsIntermediate, QObject *parent = nullptr);
    ~RecordingPreviewBackend() override;

    // Window management
    void show();
    void close();
    void setDefaultOutputFormat(int formatInt);

    // Property getters
    QString videoPath() const { return m_videoPath; }
    qint64 duration() const { return m_duration; }
    qint64 position() const { return m_position; }
    bool isPlaying() const { return m_isPlaying; }

    qint64 trimStart() const { return m_trimStart; }
    qint64 trimEnd() const;
    bool hasTrim() const;
    qint64 trimmedDuration() const;

    QRect cropRect() const { return m_cropRect; }
    bool hasCrop() const { return !m_cropRect.isEmpty(); }
    QSize videoSize() const { return m_videoSize; }
    int minCropSide() const { return SnapTray::VideoCropGeometry::kMinCropSide; }

    int selectedFormat() const { return m_selectedFormat; }

    bool isProcessing() const { return m_isProcessing || m_importingAudio; }
    bool canCancelExport() const;
    int processProgress() const { return m_processProgress; }
    QString processStatus() const { return m_processStatus; }

    QString errorMessage() const { return m_errorMessage; }

    // Property setters
    void setTrimStart(qint64 ms);
    void setTrimEnd(qint64 ms);
    void setSelectedFormat(int format);

    // QML actions
    Q_INVOKABLE void save();

    // What happened to a file handed over with saveRequested.
    enum class SaveOutcome { Saved, Cancelled, Failed, Protected };
    Q_ENUM(SaveOutcome)
    enum class ProjectResult { Skipped, Created, Updated, CreateFailed, UpdateFailed };
    Q_ENUM(ProjectResult)
    QUuid pendingSaveId() const { return m_awaitingSave ? m_saveId : QUuid(); }
    bool retainSourceForSave() const { return m_keepProjectForSave; }
    bool canRetryCleanup() const { return !m_cleanupPending.isEmpty(); }
    Q_INVOKABLE void retryCleanup();
    void completeTransaction(const QUuid& id, SaveOutcome outcome, const QString& path);
    // The owner of saveRequested reports the result. Until then the preview
    // stays open and keeps the source recording. Saved removes the source
    // (unless it is the saved file) and closes; Cancelled and Failed remove
    // only the derived output and keep editing, so Save can be retried.
    // `savedPath`: where it was saved, when known; the source is never
    // removed when it is that file (the user saved over the recording).
    void completeSave(SaveOutcome outcome, const QString &savedPath = QString());
    bool processIndeterminate() const { return m_processIndeterminate; }
    bool exportCloseQuestionPending() const { return m_exportCloseQuestionPending; }
    bool canRetryDraft() const { return m_draftFailed && m_errorMessage == draftWriteError(); }
    Q_INVOKABLE void retryDraft();
    bool canRetryPreviewAudio() const { return !m_previewAudioError.isEmpty() && m_errorMessage == m_previewAudioError; }
    Q_INVOKABLE void retryPreviewAudio();
    bool canRetrySave() const { return m_canRetrySave && !m_errorMessage.isEmpty(); }
    // Answers to the close-during-export question.
    Q_INVOKABLE void keepExporting();
    Q_INVOKABLE void cancelExportFromClose();
    // Stops a running MP4 export; the source is kept and no error is shown.
    Q_INVOKABLE void cancelExport();
    // Deletes the recording immediately. User-facing paths (trash button, Esc,
    // title-bar close) go through requestDiscard() so they ask first.
    Q_INVOKABLE void discard();
    Q_INVOKABLE void requestDiscard();
    Q_INVOKABLE void cancelDiscard();
    bool discardConfirmationPending() const { return m_discardConfirmationPending; }
    Q_INVOKABLE void toggleTrim();
    Q_INVOKABLE QString formatTime(qint64 ms) const;
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void reportPlaybackError(const QString &message);

    Q_INVOKABLE void updateVideoSize(const QSize &size);
    Q_INVOKABLE void setCropRect(const QRect &videoRect);
    Q_INVOKABLE void setCropFromView(const QRectF &viewRect, const QRectF &contentRect);
    Q_INVOKABLE QRectF cropRectInView(const QRectF &contentRect) const;
    bool hasWindowTimeline() const { return m_windowTimeline.has_value(); }
    // Window under `viewPoint` at `positionMs`, in view coordinates; empty when none.
    Q_INVOKABLE QRectF windowRectInViewAt(const QPointF &viewPoint, const QRectF &contentRect, qint64 positionMs) const;
    Q_INVOKABLE QString windowAppAt(const QPointF &viewPoint, const QRectF &contentRect, qint64 positionMs) const;
    Q_INVOKABLE void clearCrop();

    // Aspect presets and exact entry.
    int cropAspectIndex() const { return m_cropAspectIndex; }
    void setCropAspectIndex(int index);
    qreal cropAspectRatio() const;
    // The legal (even, minimum-size, aspect-locked) crop for a view rect, in
    // video pixels; the full frame when it would cover it.
    Q_INVOKABLE QRect legalCropForView(const QRectF &viewRect, const QRectF &contentRect) const;
    // A view rect for exact video-pixel input, after legalizing it.
    Q_INVOKABLE QRectF legalViewRectForVideo(int x, int y, int width, int height,
                                             const QRectF &contentRect) const;
    // The draft re-fitted to the current aspect preset (the whole frame when empty).
    Q_INVOKABLE QRectF fitViewRectToAspect(const QRectF &viewRect, const QRectF &contentRect) const;

    // Trim entry: "m:ss.mmm" text and parsing ("ss", "ss.mmm", "m:ss",
    // "m:ss.mmm", "h:mm:ss.mmm"); parseTime() returns -1 when invalid.
    Q_INVOKABLE QString formatPreciseTime(qint64 ms) const;
    Q_INVOKABLE qint64 parseTime(const QString &text) const;
    // Applies a typed trim range; false (and nothing changes) when invalid.
    Q_INVOKABLE bool setTrimFromInput(qint64 startMs, qint64 endMs);
    // Records the trim after a handle drag as one undo step.
    Q_INVOKABLE void commitTrimEdit();
    // Puts the trim back to the last recorded edit (a handle drag that was
    // cancelled leaves nothing behind).
    Q_INVOKABLE void cancelTrimEdit();

    bool canUndo() const { return m_editHistory.canUndo(); }
    bool canRedo() const { return m_editHistory.canRedo(); }
    bool hasEdits() const { return !currentEditState().isUnedited(); }
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    // Back to the unedited recording, as one undoable step.
    Q_INVOKABLE void resetEdits();

    // A usable pointer sidecar exists for this recording.
    QString pointerState() const;
    QString exportDirectory() const;
    Q_INVOKABLE void refreshExportPolicy();
    bool hasPointerData() const;
    // The options can be used with the selected format on this platform.
    bool cursorEffectsAvailable() const;
    bool clickEffectsAvailable() const;
    // Effects will be drawn into the export (and so are shown in the preview).
    bool cursorEffectsActive() const;
    bool showCursor() const { return m_cursorEffects.showCursor; }
    void setShowCursor(bool value);
    qreal cursorScale() const { return m_cursorEffects.scale; }
    void setCursorScale(qreal value);
    int cursorSmoothing() const { return int(m_cursorEffects.smoothing); }
    void setCursorSmoothing(int value);
    bool loopBack() const { return m_cursorEffects.loopBack; }
    void setLoopBack(bool value);
    int pointerStyle() const { return int(m_cursorEffects.pointerStyle); }
    void setPointerStyle(int value);
    bool steadyPointerShape() const { return m_cursorEffects.steadyShape; }
    void setSteadyPointerShape(bool value);
    int straightenPointerPath() const { return int(m_cursorEffects.straighten); }
    void setStraightenPointerPath(int value);
    int clickStyle() const { return int(m_cursorEffects.clickStyle); }
    void setClickStyle(int value);
    QColor clickColor() const { return m_cursorEffects.clickColor; }
    void setClickColor(const QColor& value);
    QColor rightClickColor() const { return m_cursorEffects.rightClickColor; }
    void setRightClickColor(const QColor& value);
    bool separateRightClickColor() const { return m_cursorEffects.separateRightClickColor; }
    void setSeparateRightClickColor(bool value);
    int pressBounce() const { return int(m_cursorEffects.pressBounce); }
    void setPressBounce(int value);
    int cursorIdleHide() const { return int(m_cursorEffects.idleHideMs); }
    void setCursorIdleHide(int ms);
    int cursorMotionBlur() const { return int(m_cursorEffects.motionBlur); }
    void setCursorMotionBlur(int level);
    int cursorStillEnd() const { return int(m_cursorEffects.stillEndMs); }
    void setCursorStillEnd(int ms);
    QVariantList pointerHiddenRanges() const;
    int selectedPointerHide() const { return m_selectedPointerHide; }
    void setSelectedPointerHide(int index);
    // Hides the pointer for a while from positionMs; returns the index of the
    // range that now covers positionMs (ranges merge), or -1.
    Q_INVOKABLE int addPointerHideAt(qint64 positionMs);
    Q_INVOKABLE void removePointerHide(int index);
    // False (nothing changes) when invalid; the range may merge with a neighbour.
    Q_INVOKABLE bool setPointerHideRange(int index, qint64 startMs, qint64 endMs);
    // Where the exported clip ends in source time, for effects tied to the
    // end; -1 until the duration is known.
    qint64 effectsClipEnd() const;
    const SnapTray::CursorTimeline* cursorTimeline() const { return m_cursorTimeline.get(); }
    std::shared_ptr<const SnapTray::CursorTimeline> cursorTimelineSnapshot() const { return m_cursorTimeline; }

    // Zoom: drawn by the same paths as the pointer effects.
    bool zoomAvailable() const;
    bool autoZoomAvailable() const;
    bool zoomEnabled() const { return m_zoom.enabled; }
    void setZoomEnabled(bool value);
    int cameraMotionBlur() const { return int(m_zoom.motionBlur); }
    void setCameraMotionBlur(int value);
    bool zoomReduceMotion() const { return m_zoom.reduceMotion; }
    void setZoomReduceMotion(bool value);
    QVariantList zoomSegments() const;
    int selectedZoom() const { return m_selectedZoom; }
    void setSelectedZoom(int index);
    const SnapTray::ZoomTrack& zoomTrack() const { return m_zoom; }
    // Replaces the automatic segments with new ones from the pointer
    // activity; segments the user added or changed are kept. Returns how
    // many were generated (0 without clicks: nothing is invented).
    Q_INVOKABLE int generateAutoZoom();
    QString autoZoomResult() const { return m_autoZoomResult; }
    int automaticZoomCount() const { return m_automaticZoomCount; }
    void autoZoomNewRecording();
    Q_INVOKABLE void dismissAutomaticZoom(bool disable = false);

    // A 2x, two-second zoom at the playhead, centred on the pointer when
    // known; returns its index (or -1).
    Q_INVOKABLE int addZoomAt(qint64 positionMs);
    Q_INVOKABLE void removeZoom(int index);
    Q_INVOKABLE void setZoomFollow(int index, bool follow);
    Q_INVOKABLE void setZoomScale(int index, qreal scale);
    Q_INVOKABLE bool setZoomRange(int index, qint64 startMs, qint64 endMs);
    Q_INVOKABLE void setZoomFocusFromView(int index, const QPointF& viewPoint, const QRectF& contentRect);
    // The part of the picture shown at positionMs, in view coordinates.
    Q_INVOKABLE QRectF zoomViewportInView(qint64 positionMs, const QRectF& contentRect) const;
    // Masks: burned into every export, never only shown in the preview.
    bool masksAvailable() const { return formatCanDrawEffects(); }
    QVariantList masks() const;
    int selectedMask() const { return m_selectedMask; }
    void setSelectedMask(int index);
    const SnapTray::RedactionTrack& redaction() const { return m_redaction; }
    // A solid mask over the middle of the picture for the whole recording;
    // returns its index (or -1 when masks cannot be exported).
    Q_INVOKABLE int addMask();
    Q_INVOKABLE void removeMask(int index);
    Q_INVOKABLE void setMaskRectFromView(int index, const QRectF& viewRect, const QRectF& contentRect);
    Q_INVOKABLE void moveMaskFromView(int index, const QPointF& topLeft, const QRectF& contentRect);
    Q_INVOKABLE QRectF maskRectInView(int index, const QRectF& contentRect) const;
    Q_INVOKABLE void setMaskStyle(int index, int style);
    // endMs -1 = to the end; false (nothing changes) when invalid.
    Q_INVOKABLE bool setMaskRange(int index, qint64 startMs, qint64 endMs);

    // Editable projects (#191). A project's source and sidecars are never
    // deleted by saving or closing; saving updates its recipe instead.
    void setProject(const SnapTray::RecordingProject& project);
    // The area chosen before recording (#194), in video pixels: the crop the
    // preview opens with. Undo starts from it; Reset Crop clears it.
    void setInitialCrop(const QRect& videoRect);
private:
    QRect m_pendingInitialCrop;
    void applyPendingInitialCrop();
public:
    bool isProject() const { return m_project.has_value(); }
    // Edits waiting for the player's size (a project's recipe, an area chosen
    // before recording): no Save until they are applied.
    bool projectLoading() const { return m_projectRecipePending || !m_pendingInitialCrop.isEmpty() || m_pendingDraft.has_value() || !m_pendingSessionBaseline.isEmpty(); }
    // A reopened project whose edits differ from the ones it was opened with.
    bool hasUnsavedProjectChanges() const;
    QString projectDir() const { return m_project ? m_project->dir : QString(); }
    // Saving keeps (or updates) a project.
    bool keepsProject() const;
    // The edits and export choices, for a project.
    QJsonObject currentRecipe() const;

    // Whether this recording owns separate microphone and system tracks.
    bool hasSeparateTracks() const { return m_hasSeparateTracks; }
    // Undoable separate-track mixing, for MP4 recordings with both tracks.
    bool audioMixAvailable() const;
    bool audioMixActive() const { return (audioMixAvailable() && !m_audioMix.isNeutral()) || !m_audioClips.isEmpty(); }
    SnapTray::AudioMixSettings audioMix() const { return m_audioMix; }
    qreal microphoneGainDb() const { return m_audioMix.microphoneGainDb; }
    void setMicrophoneGainDb(qreal db);
    qreal systemAudioGainDb() const { return m_audioMix.systemAudioGainDb; }
    void setSystemAudioGainDb(qreal db);
    bool microphoneMuted() const { return m_audioMix.microphoneMuted; }
    void setMicrophoneMuted(bool value);
    bool systemAudioMuted() const { return m_audioMix.systemAudioMuted; }
    void setSystemAudioMuted(bool value);
    bool microphoneNoiseReduction() const { return m_audioMix.microphoneNoiseReduction; }
    void setMicrophoneNoiseReduction(bool value);

    QVariantList shapes() const;
    const SnapTray::ShapeTrack& shapeTrack() const { return m_shapes; }
    int selectedShape() const { return m_selectedShape; }
    void setSelectedShape(int index);
    Q_INVOKABLE QVariantMap shapePointsInView(int index, const QRectF& picture) const;
    Q_INVOKABLE int addShapeFromView(int kind, const QPointF& from, const QPointF& to, const QRectF& picture);
    Q_INVOKABLE void setShapeGeometryFromView(int index, const QPointF& from, const QPointF& to, const QRectF& picture);
    Q_INVOKABLE void setShapeOption(int index, const QString& key, const QVariant& value);
    Q_INVOKABLE bool setShapeRange(int index, qint64 start, qint64 end);
    Q_INVOKABLE void removeShape(int index);
    bool audioClipsAvailable() const { return m_selectedFormat == MP4 && mp4Capabilities().audioMix; }
    bool importingAudio() const { return m_importingAudio; }
    QVariantList audioClips() const;
    int selectedAudioClip() const { return m_selectedAudioClip; }
    void setSelectedAudioClip(int index);
    Q_INVOKABLE void chooseAudioClip();
    Q_INVOKABLE void addAudioClip(const QUrl& file);
    Q_INVOKABLE void removeAudioClip(int index);
    Q_INVOKABLE bool setAudioClipRange(int index, qint64 start, qint64 end);
    Q_INVOKABLE void setAudioClipOption(int index, const QString& key, const QVariant& value);
    // Text and image overlays (#188), undoable; drawn where masks are.
    bool overlaysAvailable() const { return formatCanDrawEffects(); }
    QVariantList overlays() const;
    const SnapTray::OverlayTrack& overlayTrack() const { return m_overlays; }
    int selectedOverlay() const { return m_selectedOverlay; }
    void setSelectedOverlay(int index);
    // A title at the playhead for three seconds; returns its index (-1 when overlays cannot be drawn).
    Q_INVOKABLE int addTextOverlay(qint64 positionMs);
    // An image (a logo) for the whole recording; -1 when unreadable.
    Q_INVOKABLE int addImageOverlay(const QUrl& file);
    Q_INVOKABLE int chooseOverlayImage();
    Q_INVOKABLE void removeOverlay(int index);
    Q_INVOKABLE void setOverlayText(int index, const QString& text);
    Q_INVOKABLE void setOverlayFontFamily(int index, const QString& family);
    Q_INVOKABLE void setOverlaySize(int index, qreal size);
    Q_INVOKABLE void setOverlayColor(int index, const QColor& color);
    Q_INVOKABLE void setOverlayBackground(int index, int background);
    Q_INVOKABLE void setOverlayAlign(int index, int align);
    Q_INVOKABLE void setOverlayOpacity(int index, qreal opacity);
    // endMs -1 = to the end; false (nothing changes) when invalid.
    Q_INVOKABLE bool setOverlayRange(int index, qint64 startMs, qint64 endMs);
    // Where an overlay is drawn, in view coordinates, for the picture shown at pictureInView.
    Q_INVOKABLE QRectF overlayRectInView(int index, const QRectF& pictureInView) const;
    // Moves (and for a resized rect, scales) an overlay from a rect in view coordinates.
    Q_INVOKABLE void setOverlayRectFromView(int index, const QRectF& viewRect, const QRectF& pictureInView);

    // Shortcut hints (#187); undoable, remembered as the last look.
    bool hasKeyData() const { return m_keyTimeline && !m_keyTimeline->strokes.empty(); }
    int recordedKeyCount() const { return m_keyTimeline ? int(m_keyTimeline->strokes.size()) : 0; }
    bool keyOverlayAvailable() const { return hasKeyData() && formatCanDrawEffects(); }
    bool keyOverlayActive() const { return keyOverlayAvailable() && m_keyOverlay.enabled; }
    const SnapTray::KeyTimeline* keyTimeline() const { return m_keyTimeline.get(); }
    SnapTray::KeyOverlaySettings keyOverlay() const { return m_keyOverlay; }
    bool keyOverlayEnabled() const { return m_keyOverlay.enabled; }
    void setKeyOverlayEnabled(bool value);
    int keyOverlayPosition() const { return int(m_keyOverlay.position); }
    void setKeyOverlayPosition(int value);
    int keyOverlaySize() const { return int(m_keyOverlay.size); }
    void setKeyOverlaySize(int value);
    int keyOverlayStyle() const { return int(m_keyOverlay.style); }
    void setKeyOverlayStyle(int value);
    int keyOverlayDisplayMs() const { return int(m_keyOverlay.displayMs); }
    void setKeyOverlayDisplayMs(int value);

    // Cuts and speed changes (#185), undoable footage edits.
    QVariantList timelineParts() const;
    QVariantList timelineSplits() const;
    // Something is cut out or plays at another speed inside the trim.
    bool hasTimelineEdits() const;
    // More than one kept part, or one at another speed: the export joins parts.
    bool needsSegments() const;
    // The selected format's export can join parts on this system.
    bool timelineEditsAvailable() const;
    qint64 outputDuration() const { return trimmedDuration(); }
    // The kept parts inside the trim: the one source/output mapping.
    SnapTray::TimelineMap timelineMap() const;
    const SnapTray::TimelineEdit& timelineEdit() const { return m_timeline; }
    Q_INVOKABLE int timelinePartAt(qint64 sourceMs) const { return m_timeline.partAt(sourceMs); }
    // Split at the playhead; false when a part would get too short.
    Q_INVOKABLE bool splitAt(qint64 sourceMs);
    Q_INVOKABLE void removeSplit(int index);
    // While dragging: moves without an undo step; commitTimelineEdit() records it.
    Q_INVOKABLE bool moveSplit(int index, qint64 sourceMs);
    // Where split `index` may be dragged to: `sourceMs` kept between its
    // neighbours (each part at least TimelineEdit::kMinPartMs); -1 if none.
    Q_INVOKABLE qint64 legalSplitPosition(int index, qint64 sourceMs) const;
    Q_INVOKABLE void commitTimelineEdit();
    // Folds the timeline into the step the same gesture recorded first, so a
    // held arrow key on a split is one undo step, kept up to date per repeat.
    Q_INVOKABLE void amendTimelineEdit();
    Q_INVOKABLE void setPartDeleted(int part, bool deleted);
    Q_INVOKABLE void setPartSpeed(int part, qreal speed);
    Q_INVOKABLE void setPartKeepSound(int part, bool keep);
    // Playback follows the edit: where to continue from positionMs (itself
    // when shown; the next kept part; -1 to start over), and how fast.
    Q_INVOKABLE qint64 playbackTarget(qint64 positionMs) const;
    Q_INVOKABLE qreal playbackSpeedAt(qint64 positionMs) const;
    // The exported time a source time lands at (-1 when it is cut out).
    Q_INVOKABLE qint64 outputTimeAt(qint64 sourceMs) const;

    // The frame around the export (#184); undoable, remembered as the last look.
    bool appearanceAvailable() const { return formatCanDrawEffects(); }
    // Enabled and drawable in the selected format.
    bool appearanceActive() const { return m_appearance.enabled && appearanceAvailable(); }
    const SnapTray::RecordingAppearance& appearance() const { return m_appearance; }
    bool appearanceEnabled() const { return m_appearance.enabled; }
    void setAppearanceEnabled(bool value);
    int appearanceBackground() const { return int(m_appearance.background); }
    void setAppearanceBackground(int value);
    int appearanceGradientPreset() const { return m_appearance.gradientPreset; }
    void setAppearanceGradientPreset(int value);
    QColor appearanceSolidColor() const { return m_appearance.solidColor; }
    void setAppearanceSolidColor(const QColor& value);
    QString appearanceImagePath() const { return m_appearance.imagePath; }
    QUrl appearanceImageUrl() const
    {
        return m_appearance.imagePath.isEmpty() ? QUrl() : QUrl::fromLocalFile(m_appearance.imagePath);
    }
    QString appearanceImageName() const;
    // Uses an image file as the background; false (nothing changes) when it cannot be read.
    Q_INVOKABLE bool setAppearanceImage(const QUrl& file);
    // Asks for an image file and uses it as the background; false when cancelled or unreadable.
    Q_INVOKABLE bool chooseAppearanceImage();
    int appearancePadding() const { return int(m_appearance.padding); }
    void setAppearancePadding(int value);
    int appearanceCorners() const { return int(m_appearance.corners); }
    void setAppearanceCorners(int value);
    bool appearanceShadow() const { return m_appearance.shadow; }
    void setAppearanceShadow(bool value);
    bool appearanceBorder() const { return m_appearance.border; }
    void setAppearanceBorder(bool value);
    int appearanceAspectRatio() const { return int(m_appearance.aspectRatio); }
    void setAppearanceAspectRatio(int value);
    QVariantList appearanceGradients() const;
    QColor appearanceGradientStart() const { return m_appearance.frameStyle().gradientStart; }
    QColor appearanceGradientEnd() const { return m_appearance.frameStyle().gradientEnd; }
    QVariantList frameStyleModel() const;
    int currentFrameStyle() const;
    bool frameStylesFull() const;
    int maxFrameStyles() const;
    // Applies a saved style; the blurred-video or image background stays.
    Q_INVOKABLE void applyFrameStyle(int index);
    // Saves the frame's look under name (trimmed): an existing name (any
    // case) is updated, otherwise a new style is added while there is room.
    Q_INVOKABLE bool saveFrameStyle(const QString& name);
    Q_INVOKABLE bool renameFrameStyle(int index, const QString& name);
    Q_INVOKABLE void deleteFrameStyle(int index);
    Q_INVOKABLE bool frameStyleNameTaken(const QString& name, int exceptIndex = -1) const;
    Q_INVOKABLE QString suggestedFrameStyleName() const;
    // The picture the export starts from (the crop, or the whole video).
    QSize exportContentSize() const;
    // The framed canvas in view coordinates, for a picture shown at contentInView.
    Q_INVOKABLE QRectF appearanceCanvasInView(const QRectF& contentInView) const;
    // The masked picture for a blurred background in the preview (small).
    QImage appearancePreviewFrame() const { return m_appearancePreviewFrame; }

    // Export options are remembered choices, outside edit undo (like format).
    // GIF/WebP each keep their own choices.
    QVariantMap animatedOptions() const;
    QString animatedSizeText() const;
    Q_INVOKABLE void setAnimatedOption(const QString& key, const QVariant& value);
    SnapTray::AnimatedExportOptions selectedAnimatedOptions() const;
    // MP4 export options (#190).
    int mp4Resolution() const { return int(m_mp4Options.resolution); }
    void setMp4Resolution(int value);
    int mp4CustomWidth() const { return m_mp4Options.customWidth; }
    void setMp4CustomWidth(int value);
    int mp4FrameRate() const { return m_mp4Options.frameRate; }
    void setMp4FrameRate(int value);
    int mp4Quality() const { return int(m_mp4Options.quality); }
    void setMp4Quality(int value);
    int mp4Codec() const { return int(m_mp4Options.codec); }
    void setMp4Codec(int value);
    bool mp4OutputOptionsAvailable() const;
    bool mp4HevcAvailable() const;
    bool hevcCheckFailed() const { return m_hevcCheckFailed; }
    Q_INVOKABLE void retryHevcCheck();
    // The options as this system applies them (unsupported ones fall back).
    SnapTray::Mp4ExportOptions effectiveMp4Options() const;
    // True when the options change the MP4 stream (size, frame rate, codec):
    // that is an export, not a move of the unedited recording.
    bool mp4OptionsActive() const;
    QSize mp4OutputSize() const;
    QSize exportSize() const;
    int mp4OutputFrameRate() const;
    int mp4SourceFrameRate() const;
    qint64 mp4EstimatedBytes() const;
    QString mp4EstimateText() const;
    // True once the source has been probed (starts the probe if needed).
    bool sourceProbeReady() const;
    // Video bytes the export needs for the parts it keeps, as the recording
    // spent them; -1 when the recording's sample table cannot tell.
    qint64 keptSourceVideoBytes() const;
    // Effects that add picture the recording never had.
    bool pictureEffectsActive() const;

    // Anything drawn into the export: masks, pointer effects or zoom.
    bool effectsActive() const;
    SnapTray::CursorEffectSettings cursorEffects() const { return m_cursorEffects; }
    SnapTray::CursorEffectSettings renderedCursorEffects() const {
        auto settings = m_cursorEffects;
        if (m_selectedFormat == MP4) settings.loopBack = false;
        return settings;
    }

    // Called by QML VideoPlaybackItem position/duration updates
    Q_INVOKABLE void updatePosition(qint64 ms);
    Q_INVOKABLE void updateDuration(qint64 ms);
    Q_INVOKABLE void updatePlayingState(bool playing);

signals:
    void masksChanged();
    void selectedMaskChanged();
    void windowTimelineChanged();
    void cursorEffectsChanged();
    void selectedPointerHideChanged();
    void mp4OptionsChanged();
    void mp4CapabilitiesChanged();
    void animatedOptionsChanged();
    void appearanceChanged();
    void frameStylesChanged();
    void frameStyleStateChanged();
    void timelineChanged();
    void keyOverlayChanged();
    void overlaysChanged();
    void audioMixChanged();
    void shapesChanged();
    void selectedShapeChanged();
    void audioClipsChanged();
    void selectedAudioClipChanged();
    void projectChanged();
    void selectedOverlayChanged();
    void appearancePreviewFrameChanged();
    void mp4EstimateChanged();
    void exportSizeChanged();
    void zoomChanged();
    void selectedZoomChanged();
    // External interface consumed by MainApplication. `outputSize` is the
    // pixel size of a cropped export (for the filename's {w}x{h}); it is
    // empty when the output is not cropped.
    void saveRequested(const QString &videoPath, const QSize &outputSize, const QUuid& id);
    void exportCommitted(const QUuid& id, const QString& path, qint64 bytes, ProjectResult project,
                         const SnapTray::RecordingFileUtils::CleanupFiles& pending);
    void discardRequested(const QString &videoPath);
    void closed(bool saved);

    // Property change notifications
    void durationChanged();
    void positionChanged();
    void stateChanged();
    void trimRangeChanged();
    void outputDurationChanged();
    void formatChanged();
    void processingChanged();
    void processProgressChanged();
    void processStatusChanged();
    void errorMessageChanged();
    void discardConfirmationChanged();
    void cropAspectChanged();
    void exportCloseQuestionChanged();
    void editHistoryChanged();
    void cropRectChanged();
    void videoSizeChanged();

private:
    friend class tst_RecordingPreviewExport;
    friend class tst_RecordingProjectSave;
    friend class tst_RecordingPreviewCrop;
    friend class tst_RecordingPreviewDiscard;
    friend class tst_RecordingPreviewZoom;
    friend class tst_RecordingPreviewMasks;

    // Test seam: when set, replaces IVideoTranscoder::create() for MP4 edit
    // exports. Empty (the default, and always in production) = native factory.
    using TranscoderFactory = std::function<std::unique_ptr<IVideoTranscoder>()>;
    static TranscoderFactory& transcoderFactoryOverride();
    // Test seam for the user's output quality; empty means read
    // RecordingSettingsManager at save time.
    static std::function<int()>& outputQualityOverride();
    // Test seam for free space next to the recording; empty means QStorageInfo.
    static std::function<qint64(const QString&)>& freeBytesForPathOverride();

    void finishClose();
    bool eventFilter(QObject* watched, QEvent* event) override;

    void ensureView();
    void applyPlatformWindowFlags();
    void syncCursorSurface();
    void performFormatConversion(OutputFormat format);
    // smartSave: no edits -- move the file if it already meets the user's
    // target bitrate, otherwise re-encode the full range at that bitrate.
    void performTranscode(bool smartSave);
    void finishProcessing();

    void setErrorMessage(const QString &msg);

    // View
    QQuickView *m_view = nullptr;
    QPointer<VideoPlaybackItem> m_previewPlayer;

    // Video
    QString m_videoPath;
    int m_outputQuality = -1; // snapshot taken when save() begins
    // False when the recording was captured at the selected quality, so an
    // unedited save never needs a re-encode.
    bool m_recordedAsIntermediate = true;
    qint64 m_duration = 0;
    qint64 m_position = 0;
    bool m_isPlaying = false;

    // Trim
    qint64 m_trimStart = 0;
    qint64 m_trimEnd = -1;  // -1 means end of video

    // Crop
    QRect m_cropRect;
    QSize m_videoSize;
    std::optional<SnapTray::WindowTimeline> m_windowTimeline;
    std::shared_ptr<const SnapTray::CursorTimeline> m_cursorTimeline;
    SnapTray::CursorEffectSettings m_cursorEffects;
    int m_selectedPointerHide = -1;
    // What the platform's MP4 transcoder can do, asked once.
    struct Mp4Capabilities {
        bool frameFilter = false;
        bool outputOptions = false;
        std::optional<bool> hevc = false; // Unknown while probing or on tool failure.
        bool segments = false;
        bool audioMix = false;
    };
    bool m_hevcCheckFailed = false;
    mutable std::optional<Mp4Capabilities> m_mp4Capabilities;
    const Mp4Capabilities& mp4Capabilities() const;
    // The source file's probe, read once (for the frame rate and estimate).
    // Probed once, off the GUI thread (a probe can read the whole file):
    // empty until it is ready, then mp4EstimateChanged() (PR #197 review).
    mutable std::optional<VideoFileProbe> m_sourceProbe;
    mutable bool m_sourceProbePending = false;
    bool m_retryProbeAfterLoad = false;
    // Read with the probe: how many bytes each part of the source holds.
    mutable std::shared_ptr<const SnapTray::Mp4VideoSamples> m_sourceSamples;
    mutable bool m_sourceSamplesPending = false;
    // Read on first use, off the GUI thread; null until then.
    std::shared_ptr<const SnapTray::Mp4VideoSamples> sourceSamples() const;
    const VideoFileProbe& sourceProbe() const;
    SnapTray::Mp4ExportOptions m_mp4Options;
    SnapTray::AnimatedExportOptions m_gifOptions, m_webpOptions;
    qint64 m_animatedBytes = 0;
    SnapTray::RecordingAppearance m_appearance;
    QString m_selectedFrameStyleName;
    SnapTray::TimelineEdit m_timeline;
    std::shared_ptr<const SnapTray::KeyTimeline> m_keyTimeline;
    SnapTray::KeyOverlaySettings m_keyOverlay;
    SnapTray::OverlayTrack m_overlays;
    SnapTray::ShapeTrack m_shapes;
    int m_selectedShape = -1;
    qint64 shapeFramePosition() const;
    QRectF shapeViewport() const;
    QPointF shapePointFromView(const QPointF& point, const QRectF& picture, int space) const;
    bool m_hasSeparateTracks = false;
    std::optional<SnapTray::RecordingProject> m_project;
    // After a save: keep this recording (or update the project) as a project.
    // False when the project could not be kept or updated: the recording
    // then stays open here (PR #203 review).
    bool keepAsProject(const QString& savedPath);
    // The recipe, with a background image copied into `projectDir`, so the
    // project does not depend on a file elsewhere (PR #203 review).
    // A new image gets a new name; the old one stays until the manifest that
    // stops using it is written (PR #203 review). `copied` names a file this
    // call created, to remove if that write fails. nullopt means an active
    // background could not be prepared; never persist its external path.
    std::optional<QJsonObject> recipeForProject(const QString& projectDir, QJsonObject recipe, QString* copied = nullptr, QString* error = nullptr) const;
    QString m_projectSaveError;
    // Test seam for an I/O failure while copying the selected background.
    std::function<bool(const QString&, const QString&)> m_copyProjectBackgroundForTests;
    // Background images in `projectDir` the recipe no longer uses.
    static void removeUnusedBackgrounds(const QString& projectDir, const QJsonObject& recipe);
    // Auto Zoom is armed only for a fresh recording.
    QString m_autoZoomResult;
    int m_automaticZoomCount = 0;
    bool m_autoZoomPending = false;
    bool m_autoZoomAttempted = false;
    void applyPendingAutoZoom();
    // A project's edits wait for the player's size and length (PR #203 review).
    bool m_projectRecipePending = false;
    QJsonObject m_projectOpenedRecipe; // the reopened project's recipe, as applied
    // Applying a project's recipe: its looks are not remembered as defaults.
    bool m_restoringProject = false;
    // Remembers the frame for the next recording, never a project-owned image.
    void rememberAppearance(const SnapTray::RecordingAppearance& appearance);
    void applyPendingProjectRecipe();
    void showEditor();
    void openDraft();
    void applyPendingDraft();
    void identifyDraft();
    void setDraftBaseline();
    void scheduleDraft();
    void writeDraft();
    bool finishDraftWrite();
    bool flushDraft();
    bool clearDraft();
    static void showDraftRemovalError();
    QJsonObject exportChoices() const;
    QString m_draftIdentity;
    QTimer m_draftTimer;
    quint64 m_draftGeneration = 0;
    QFutureWatcher<bool>* m_draftWorker = nullptr;
    std::shared_ptr<QTemporaryDir> m_draftAssets;
    std::optional<QJsonObject> m_pendingDraft;
    QJsonObject m_pendingSessionBaseline;
    SnapTray::PreviewEditState m_draftBaseline;
    QJsonObject m_draftBaselineChoices;
    bool m_draftActive = false;
    bool m_draftDirty = false;
    bool m_draftFailed = false;
    static QString draftWriteError();
    SnapTray::AudioMixSettings m_audioMix;
    SnapTray::AudioClipTrack m_audioClips;
    int m_selectedAudioClip = -1;
    bool m_importingAudio = false;
    bool m_previewAudioRefreshPending = false;
    std::shared_ptr<std::atomic_bool> m_audioImportCancelToken = std::make_shared<std::atomic_bool>(false);
    void refreshPreviewAudio();
    bool m_previewAudioCacheFailed = false;
    void storeAudioClipsForRecovery();
    void editAudioMix(const std::function<void(SnapTray::AudioMixSettings&)>& change);
    // The preview plays the tracks mixed at m_audioMix (shared with the player's thread).
    struct PreviewAudio;
    std::shared_ptr<PreviewAudio> m_previewAudio;
    int m_selectedOverlay = -1;
    void editOverlays(const std::function<void(SnapTray::OverlayTrack&)>& change);
    void editKeyOverlay(const std::function<void(SnapTray::KeyOverlaySettings&)>& change);
    void editTimeline(const std::function<bool(SnapTray::TimelineEdit&)>& change, bool record = true);
    QImage m_appearancePreviewFrame;
    // The video size the effects use (the pointer data's when the player has not said).
    QSize effectsVideoSize() const;
    // The framed export size when the appearance is drawn; empty otherwise.
    QSize framedExportSize() const;
    void editAppearance(const std::function<void(SnapTray::RecordingAppearance&)>& change);
    void setAppearance(const SnapTray::RecordingAppearance& appearance);
    void editMp4Options(const std::function<void(SnapTray::Mp4ExportOptions&)>& change);
    // The picture the MP4 starts from: the crop, or the whole video.
    QSize mp4BaseSize() const;
    void setCursorEffects(const SnapTray::CursorEffectSettings& settings);
    // Draws the current zoom and pointer effects on an output frame
    // (already cropped); a snapshot of the settings.
    std::function<void(QImage&, qint64, qint64)> effectsFrameFilter() const;
    SnapTray::ZoomTrack m_zoom;
    mutable std::shared_ptr<const SnapTray::ZoomTrack> m_preparedZoom;
    std::shared_ptr<const SnapTray::ZoomTrack> preparedZoom() const;
    int m_selectedZoom = -1;
    SnapTray::RedactionTrack m_redaction;
    int m_selectedMask = -1;
    void editRedaction(const std::function<void(SnapTray::RedactionTrack&)>& change);
    void installPreviewFrameProcessor();
    QRectF zoomBounds() const;
    // The selected format's export can draw onto frames on this platform.
    bool formatCanDrawEffects() const;
    void editZoom(const std::function<void(SnapTray::ZoomTrack&)>& change);
    void editCursorEffects(const std::function<void(SnapTray::CursorEffectSettings&)>& change);
    std::optional<SnapTray::WindowSample> windowAt(const QPointF &viewPoint, const QRectF &contentRect,
                                                   qint64 positionMs) const;

    // Format
    OutputFormat m_selectedFormat = MP4;

    // Processing
    enum class ExportKind { None, MP4, Animated };
    ExportKind m_exportKind = ExportKind::None;
    bool m_isProcessing = false;
    // Shared with the MP4 export worker; set by cancelExport() or on
    // destruction to cancel it. Each export starts with a fresh token.
    std::shared_ptr<std::atomic_bool> m_exportCancelToken = std::make_shared<std::atomic_bool>(false);
    int m_processProgress = 0;
    QString m_processStatus;

    // Error
    void clearPlaybackError();
    QString m_playbackError;
    QString m_previewAudioError;
    QString m_errorMessage;

    // State
    bool m_saved = false;
    bool m_closeHandled = false;
    bool m_discardConfirmationPending = false;
    // Save hand-off: the output waiting for completeSave().
    bool m_awaitingSave = false;
    QUuid m_saveId;
    SnapTray::RecordingFileUtils::CleanupFiles m_ownedFiles;
    SnapTray::RecordingFileUtils::CleanupFiles m_cleanupPending;
    QString m_cleanupSavedPath;
    quint64 m_cleanupGeneration = 0;
    bool m_keepProjectForSave = false;
    QString m_pendingSaveOutput;
    bool m_processIndeterminate = false;
    bool m_exportCloseQuestionPending = false;
    bool m_canRetrySave = false;
    void handOffForSave(const QString &outputPath, const QSize &croppedSize);
    void setProcessPhase(const QString &status, bool indeterminate);
    int m_cropAspectIndex = 0;
    SnapTray::PreviewEditHistory m_editHistory;
    SnapTray::PreviewEditState currentEditState() const;
    void applyEditState(const SnapTray::PreviewEditState &state);
    void recordEdit();
    // The locked aspect as integers; {0, 0} when free.
    QSize aspectUnits() const;
    // Set when SnapTray itself closes the window (save, confirmed discard).
    bool m_closeApproved = false;
    bool m_applicationQuitting = false;
    QString m_cursorSurfaceId;
    QString m_cursorOwnerId;
};
