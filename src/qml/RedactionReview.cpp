#include "qml/RedactionReview.h"
#include "qml/DialogImageProvider.h"
#include "qml/QmlDialog.h"

#include <QCoreApplication>
#include <QUuid>
#include <QWidget>

namespace SnapTray {
RedactionReview::RedactionReview(const QImage& image, const QVector<QRect>& text,
                                 const QString& warning)
    : m_warning(warning)
{
    constexpr QSize kThumbnailBounds(320, 64);
    const QString prefix = QUuid::createUuid().toString(QUuid::WithoutBraces);
    for (const auto& rect : text) {
        const QRect clipped = rect.intersected(image.rect());
        if (clipped.isEmpty())
            continue;
        const QString id = prefix + '-' + QString::number(m_entries.size());
        const QImage crop = image.copy(clipped);
        DialogImageProvider::setImage(id, crop.scaled(crop.size().boundedTo(kThumbnailBounds),
                                                     Qt::KeepAspectRatio, Qt::SmoothTransformation));
        m_entries.append({id, clipped});
    }
}

RedactionReview::~RedactionReview()
{
    for (const auto& entry : m_entries)
        DialogImageProvider::removeImage(entry.imageId);
}

QStringList RedactionReview::thumbnails() const
{
    QStringList urls;
    for (const auto& entry : m_entries)
        urls.append("image://dialog/" + entry.imageId);
    return urls;
}

void RedactionReview::select(int index, bool selected)
{
    if (index >= 0 && index < m_entries.size())
        m_entries[index].selected = selected;
}

QVector<QRect> RedactionReview::selectedText() const
{
    QVector<QRect> result;
    for (const auto& entry : m_entries) {
        if (entry.selected)
            result.append(entry.rect);
    }
    return result;
}

QString redactionSummary(int textRegions)
{
    if (!textRegions)
        return QCoreApplication::translate("RedactionReview", "No sensitive text detected");
    return QCoreApplication::translate("RedactionReview", "Blurred text regions: %1").arg(textRegions);
}

QmlDialog* reviewRedactions(QWidget* owner, const QImage& image, const QVector<QRect>& text,
                            ReviewCallback callback, const QString& warning)
{
    auto* review = new RedactionReview(image, text, warning);
    auto* dialog = new QmlDialog(QUrl("qrc:/SnapTrayQml/dialogs/RedactionReview.qml"),
                                 review, "viewModel", owner);
    dialog->setModal(true);
    if (!dialog->prepare()) {
        delete dialog;
        return nullptr;
    }
    QObject::connect(review, &RedactionReview::apply, dialog, [dialog, review, callback] {
        QObject::disconnect(dialog, &QmlDialog::closed, review, nullptr);
        auto selectedText = review->selectedText();
        dialog->close();
        callback(true, std::move(selectedText));
    });
    QObject::connect(review, &RedactionReview::cancel, dialog, &QmlDialog::close);
    QObject::connect(dialog, &QmlDialog::closed, review, [dialog, callback] {
        dialog->deleteLater();
        callback(false, {});
    }, Qt::SingleShotConnection);
    return dialog;
}

void abandonRedactionReview(QPointer<QmlDialog>& dialog)
{
    if (dialog) {
        // The owner is closing. Release the modal window without invoking a
        // completion callback that still refers to its widgets.
        dialog->blockSignals(true);
        delete dialog.data();
    }
}
}
