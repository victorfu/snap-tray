#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class QKeyEvent;

class RegionControlViewModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by RegionSelector")
    Q_PROPERTY(bool radiusFocused READ radiusFocused NOTIFY keyboardFocusChanged)
    Q_PROPERTY(bool ratioFocused READ ratioFocused NOTIFY keyboardFocusChanged)
    Q_PROPERTY(bool popupBelow READ popupBelow NOTIFY popupBelowChanged)
    Q_PROPERTY(bool radiusEnabled READ isRadiusEnabled WRITE setRadiusEnabled NOTIFY radiusEnabledChanged)
    Q_PROPERTY(int currentRadius READ currentRadius WRITE setCurrentRadius NOTIFY currentRadiusChanged)
    Q_PROPERTY(int maxRadius READ maxRadius CONSTANT)
    Q_PROPERTY(bool ratioLocked READ isRatioLocked NOTIFY ratioLockChanged)
    Q_PROPERTY(int ratioWidth READ ratioWidth NOTIFY ratioLockChanged)
    Q_PROPERTY(int ratioHeight READ ratioHeight NOTIFY ratioLockChanged)
    Q_PROPERTY(QString ratioText READ ratioText NOTIFY ratioLockChanged)

public:
    explicit RegionControlViewModel(QObject* parent = nullptr);

    enum class Focus { None, Radius, Ratio };
    bool radiusFocused() const { return m_focus == Focus::Radius; }
    bool ratioFocused() const { return m_focus == Focus::Ratio; }
    bool hasKeyboardFocus() const { return m_focus != Focus::None; }
    void setKeyboardFocus(Focus focus);
    void clearKeyboardFocus() { setKeyboardFocus(Focus::None); }
    bool handleNavigationKey(QKeyEvent* event);

    bool popupBelow() const { return m_popupBelow; }
    void setPopupBelow(bool below);

    bool isRadiusEnabled() const { return m_radiusEnabled; }
    void setRadiusEnabled(bool enabled);

    int currentRadius() const { return m_currentRadius; }
    void setCurrentRadius(int radius);
    void restoreRadius(int radius);

    int maxRadius() const { return 100; }

    bool isRatioLocked() const { return m_ratioLocked; }
    int ratioWidth() const { return m_ratioWidth; }
    int ratioHeight() const { return m_ratioHeight; }
    QString ratioText() const;

    void setLockedRatio(int w, int h);

    Q_INVOKABLE void toggleRadius();
    Q_INVOKABLE void toggleLock();
    Q_INVOKABLE void incrementRadius();
    Q_INVOKABLE void decrementRadius();

signals:
    void keyboardFocusChanged();
    void popupBelowChanged();
    void radiusChanged(int radius);
    void radiusEnabledChanged(bool enabled);
    void lockChanged(bool locked);
    void currentRadiusChanged();
    void ratioLockChanged();

private:
    Focus m_focus = Focus::None;
    bool m_popupBelow = false;
    int m_currentRadius = 0;
    bool m_radiusEnabled = false;
    bool m_ratioLocked = false;
    int m_ratioWidth = 1;
    int m_ratioHeight = 1;
};
