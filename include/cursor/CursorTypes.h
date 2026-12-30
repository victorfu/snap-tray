#ifndef CURSORTYPES_H
#define CURSORTYPES_H

#include <QCursor>
#include <QString>

enum class CursorStyleId {
    LegacyCursor = 0,
    Arrow,
    PointingHand,
    Crosshair,
    OpenHand,
    ClosedHand,
    TextBeam,
    Move,
    ResizeHorizontal,
    ResizeVertical,
    ResizeDiagonalForward,
    ResizeDiagonalBackward,
    MosaicBrush,
    EraserBrush,
};

struct CursorStyleSpec {
    CursorStyleId styleId = CursorStyleId::Crosshair;
    QCursor legacyCursor;
    int primaryValue = 0;

    static CursorStyleSpec fromShape(Qt::CursorShape shape)
    {
        CursorStyleSpec spec;
        switch (shape) {
        case Qt::ArrowCursor:
            spec.styleId = CursorStyleId::Arrow;
            break;
        case Qt::PointingHandCursor:
            spec.styleId = CursorStyleId::PointingHand;
            break;
        case Qt::CrossCursor:
            spec.styleId = CursorStyleId::Crosshair;
            break;
        case Qt::OpenHandCursor:
            spec.styleId = CursorStyleId::OpenHand;
            break;
        case Qt::ClosedHandCursor:
            spec.styleId = CursorStyleId::ClosedHand;
            break;
        case Qt::IBeamCursor:
            spec.styleId = CursorStyleId::TextBeam;
            break;
        case Qt::SizeAllCursor:
            spec.styleId = CursorStyleId::Move;
            break;
        case Qt::SizeHorCursor:
            spec.styleId = CursorStyleId::ResizeHorizontal;
            break;
        case Qt::SizeVerCursor:
            spec.styleId = CursorStyleId::ResizeVertical;
            break;
        case Qt::SizeFDiagCursor:
            spec.styleId = CursorStyleId::ResizeDiagonalForward;
            break;
        case Qt::SizeBDiagCursor:
            spec.styleId = CursorStyleId::ResizeDiagonalBackward;
            break;
        default:
            spec.styleId = CursorStyleId::LegacyCursor;
            spec.legacyCursor = QCursor(shape);
            break;
        }

        if (spec.styleId != CursorStyleId::LegacyCursor) {
            spec.legacyCursor = QCursor(shape);
        }
        return spec;
    }

    static CursorStyleSpec fromCursor(const QCursor& cursor)
    {
        const Qt::CursorShape shape = cursor.shape();
        if (!cursor.pixmap().isNull() && shape == Qt::BitmapCursor) {
            CursorStyleSpec spec;
            spec.styleId = CursorStyleId::LegacyCursor;
            spec.legacyCursor = cursor;
            return spec;
        }

        CursorStyleSpec spec = fromShape(shape);
        if (spec.styleId == CursorStyleId::LegacyCursor) {
            spec.legacyCursor = cursor;
        }
        return spec;
    }

    bool operator==(const CursorStyleSpec& other) const
    {
        return styleId == other.styleId &&
               primaryValue == other.primaryValue &&
               legacyCursor.shape() == other.legacyCursor.shape() &&
               legacyCursor.pixmap().cacheKey() == other.legacyCursor.pixmap().cacheKey();
    }

    bool operator!=(const CursorStyleSpec& other) const
    {
        return !(*this == other);
    }
};

enum class CursorRequestSource {
    SurfaceDefault = 0,
    Tool,
    Hover,
    Selection,
    Drag,
    Overlay,
    Popup,
    TextEditor,
    LayoutMode,
    Override,
};

inline int cursorPriorityForRequestSource(CursorRequestSource source)
{
    switch (source) {
    case CursorRequestSource::SurfaceDefault:
        return 50;
    case CursorRequestSource::Tool:
        return 100;
    case CursorRequestSource::Hover:
        return 150;
    case CursorRequestSource::Selection:
        return 200;
    case CursorRequestSource::Drag:
        return 300;
    case CursorRequestSource::TextEditor:
        return 400;
    case CursorRequestSource::LayoutMode:
        return 650;
    case CursorRequestSource::Overlay:
        return 700;
    case CursorRequestSource::Override:
        return 800;
    case CursorRequestSource::Popup:
        return 900;
    }

    return 0;
}

enum class CursorSurfaceMode {
    Legacy = 0,
    Shadow,
    Authority,
};

#endif // CURSORTYPES_H
