#pragma once

#include "recording/RecordingProject.h"

#include <QObject>
#include <QVariantList>

namespace SnapTray {

// The kept recording projects (#191), for the Recording Library dialog.
class RecordingLibraryViewModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList projects READ projects NOTIFY projectsChanged)
    Q_PROPERTY(QString totalSizeText READ totalSizeText NOTIFY projectsChanged)
    // Read live from settings; refresh() re-announces them, so a Library
    // reopened after a Settings change shows the current values.
    Q_PROPERTY(bool keepProjects READ keepProjects NOTIFY projectsChanged)
    Q_PROPERTY(int cleanupDays READ cleanupDays NOTIFY projectsChanged)
    Q_PROPERTY(bool checkingSource READ checkingSource NOTIFY recoveryChanged)
    Q_PROPERTY(QString recoveryError READ recoveryError NOTIFY recoveryChanged)
    Q_PROPERTY(QString recoveryDescription READ recoveryDescription NOTIFY recoveryChanged)

public:
    explicit RecordingLibraryViewModel(QObject* parent = nullptr);

    // Re-reads the projects folder.
    Q_INVOKABLE void refresh();
    QVariantList projects() const { return m_rows; }
    QString totalSizeText() const;
    bool keepProjects() const;
    int cleanupDays() const;
    int count() const { return m_items.size(); }
    const QList<RecordingProject>& items() const { return m_items; }
    QString openProjectDir() const { return m_openProjectDir; }
    // The project open in the preview: it can be neither opened again nor
    // deleted until the preview closes.
    void setOpenProjectDir(const QString& dir);

    // Opens the project in the preview (the dialog closes on success).
    Q_INVOKABLE void open(int index);
    bool checkingSource() const { return m_checking; }
    QString recoveryError() const { return m_error; }
    QString recoveryDescription() const;
    Q_INVOKABLE void cancelRecovery();
    Q_INVOKABLE void confirmRecovery();
    // Deletes the project folder: its recording, sidecars and edits. The
    // file saved from it stays.
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE void showInFolder(int index);
    // Opens the folder of the file last saved from the project, if it exists.
    Q_INVOKABLE void showSavedFile(int index);
    Q_INVOKABLE void close();

signals:
    void recoveryChanged();
    void confirmationRequested();
    void projectsChanged();
    void itemsChanged(); // structural/metadata changes, not thumbnail completion
    void thumbnailChanged(const QString& projectDir);
    void openRequested(const QString& projectDir);
    void closeRequested();

private:
    void rebuildRows();
    void checkSource(const RecordingProject& damaged, bool committing);
    void recoveryFailed();

    quint64 m_generation = 0;
    bool m_checking = false;
    QString m_error;
    RecordingProjects::RecoveryCheck m_check;
    QList<RecordingProject> m_items;
    QVariantList m_rows;
    qint64 m_totalBytes = 0;
    QString m_openProjectDir;
};

} // namespace SnapTray
