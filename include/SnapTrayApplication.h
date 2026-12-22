#pragma once

#include <QApplication>
#include <QEvent>
#include <QPointer>

#include "PinWindowManager.h"
#include "RecordingManager.h"

class SnapTrayApplication : public QApplication
{
public:
    using QApplication::QApplication;

    void setRecordingManager(RecordingManager* manager) { m_recording = manager; }
    void setPinWindowManager(PinWindowManager* manager) { m_pins = manager; }

    bool notify(QObject* receiver, QEvent* event) override
    {
        // Quit must not enter teardown (which aborts the active encoder).
        // Let Stop finish through the normal preview or quick-save path first.
        if (receiver == this && event->type() == QEvent::Quit && m_recording) {
            const auto state = m_recording->state();
            if (state == RecordingManager::State::Recording || state == RecordingManager::State::Paused
                || state == RecordingManager::State::Encoding) {
                event->ignore();
                if (state != RecordingManager::State::Encoding) m_recording->stopRecording();
                return true;
            }
        }
        // Other quit observers (including Recording Preview) may stop work or
        // schedule cleanup. Finish the pin prompts before they see Quit.
        if (receiver == this && event->type() == QEvent::Quit && m_pins
            && !m_pins->confirmApplicationQuit()) {
            event->ignore();
            return true;
        }
        return QApplication::notify(receiver, event);
    }

private:
    QPointer<RecordingManager> m_recording;
    QPointer<PinWindowManager> m_pins;
};
