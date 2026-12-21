#pragma once

#include "detection/LiveTextSelection.h"
#include <QPointer>
#include <QWidget>

class RecognitionSession;
class ToolbarViewModelBase;

// A child of the display widget only. The image and annotation layer used
// for export never contain the temporary selection.
class LiveTextOverlay final : public QWidget
{
    Q_OBJECT
public:
    LiveTextOverlay(QWidget* host, ToolbarViewModelBase* toolbar, QRect area);
    void start(RecognitionSession* session);
    void dismiss();
    QString selectedText() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void copy();
    int hit(QPointF point, bool nearest = false) const;
    void select(int anchor, int cursor);
    void hover(int word);
    QPointer<ToolbarViewModelBase> m_toolbar;
    int m_previousTool;
    bool m_followSize;
    bool m_dismissed = false;
    bool m_dragging = false;
    LiveTextSelection m_selection;
    int m_anchor = -1;
    int m_cursor = -1;
    int m_hover = -1;
    QRegion m_highlight;
};
