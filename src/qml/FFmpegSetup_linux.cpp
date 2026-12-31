#include "qml/FFmpegSetup.h"
#include "qml/QmlDialog.h"
#include "encoding/FFmpegProcess.h"
#include <QClipboard>
#include <QGuiApplication>

namespace SnapTray {
namespace {
bool installed()
{
    return !FFmpeg::executable().isEmpty() && !FFmpeg::executable("ffprobe").isEmpty();
}
}

bool FFmpegSetup::ensure(QObject* owner, std::function<void()> retry)
{
    static QPointer<QmlDialog> active;
    if (active) {
        active->showCenteredOnScreen(QGuiApplication::primaryScreen());
        return false;
    }
    if (installed()) return true;
    auto* model = new FFmpegSetup;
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
    connect(model, &FFmpegSetup::ready, owner, std::move(retry), Qt::QueuedConnection);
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
