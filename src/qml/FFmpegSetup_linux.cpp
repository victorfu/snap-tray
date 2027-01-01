#include "qml/FFmpegSetup.h"
#include "qml/QmlDialog.h"
#include "encoding/FFmpegProcess.h"
#include <QClipboard>
#include <QGuiApplication>

namespace SnapTray {
bool FFmpegSetup::installed()
{
    return !FFmpeg::executable().isEmpty() && !FFmpeg::executable("ffprobe").isEmpty();
}

QString FFmpegSetup::title() const
{
    switch (m_action) {
    case Action::Record: return tr("Install FFmpeg to record");
    case Action::Recover: return tr("Install FFmpeg to check recordings");
    case Action::OpenProject: return tr("Install FFmpeg to open the project");
    case Action::Save: return tr("Install FFmpeg to save");
    }
    Q_UNREACHABLE();
}

bool FFmpegSetup::ensure(QObject* owner, Action action, std::function<void()> retry)
{
    static QPointer<QmlDialog> active;
    if (active) {
        // Even two requests from the same owner can target different projects.
        auto* model = active->findChild<FFmpegSetup*>();
        disconnect(model->m_continuation);
        if (active->parent() == owner && model->m_action == action) {
            model->m_continuation = connect(model, &FFmpegSetup::ready, owner, std::move(retry), Qt::QueuedConnection);
            active->showCenteredOnScreen(QGuiApplication::primaryScreen());
            return false;
        }
        active->close();
    }
    if (installed()) return true;
    auto* model = new FFmpegSetup(action);
    auto* dialog = new QmlDialog(QUrl("qrc:/SnapTrayQml/dialogs/FFmpegSetupDialog.qml"),
                                 model, "viewModel", owner);
    model->setParent(dialog);
    active = dialog;
    connect(dialog, &QmlDialog::closed, dialog, [dialog] {
        if (active == dialog) active = nullptr;
        dialog->deleteLater();
    });
    connect(model, &FFmpegSetup::dismissed, dialog, &QmlDialog::close);
    connect(model, &FFmpegSetup::ready, dialog, &QmlDialog::close);
    model->m_continuation = connect(model, &FFmpegSetup::ready, owner, std::move(retry), Qt::QueuedConnection);
    dialog->showCenteredOnScreen(QGuiApplication::primaryScreen());
    return false;
}

void FFmpegSetup::copyCommand()
{
    QGuiApplication::clipboard()->setText(command());
}

bool FFmpegSetup::retry()
{
    if (!installed()) return false;
    emit ready();
    return true;
}
}
