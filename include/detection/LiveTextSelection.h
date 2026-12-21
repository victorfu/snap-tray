#pragma once

#include "detection/OCRTypes.h"
#include <QRegion>

// Geometry is normalized to the visible, already oriented OCR snapshot.
// An index always identifies a native text range or a complete fallback block.
class LiveTextSelection
{
public:
    explicit LiveTextSelection(const QVector<OCRTextBlock>& blocks = {});
    int count() const { return m_words.size(); }
    int hit(QPointF normalized, bool nearest = false) const;
    QString text(int anchor, int cursor) const;
    QRegion region(int anchor, int cursor, QSize viewport) const;

private:
    struct Word {
        QRectF bounds;
        int block;
        int start;
        int length;
    };
    struct Line {
        QRectF bounds;
        int first;
        int last;
    };
    QVector<OCRTextBlock> m_blocks;
    QVector<Word> m_words;
    QVector<Line> m_lines;
};
