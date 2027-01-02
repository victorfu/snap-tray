#include <QAccessible>
#include <QtTest/QtTest>

#include "history/HistoryStore.h"
#include "PinWindowManager.h"
#include "qml/LibraryModel.h"
#include "qml/QmlHistoryWindow.h"
#include "recording/RecordingProject.h"
#include "settings/RecordingSettingsManager.h"

#include <QFile>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

using SnapTray::LibraryModel;
using SnapTray::QmlHistoryWindow;

namespace {

// Exercise the overlay layout (820–1039 px), small enough
// for the 1028x749 work area of the Windows CI runner.
constexpr QSize kWideTestSize(960, 700);

QString writeScreenshot(const QDateTime& createdAt, bool resultOnly = false)
{
    QImage image(QSize(64, 40), QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(40, 90, 160));
    SnapTray::CaptureSessionWriteRequest request;
    request.canvasImage = image;
    request.resultOnly = resultOnly;
    request.resultImage = image;
    request.selectionRect = QRect(QPoint(0, 0), image.size());
    request.annotationsJson = QByteArrayLiteral("{\"items\":[]}");
    request.canvasLogicalSize = image.size();
    request.createdAt = createdAt;
    const auto entry = SnapTray::HistoryStore::writeCaptureSession(request);
    return entry ? entry->entryDirectory : QString();
}

QString writeProject(const QTemporaryDir& dir, const QString& name, const QString& savedPath)
{
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::WriteOnly)) return {};
    file.write(QByteArray(2048, 'v'));
    file.close();
    QImage thumbnail(32, 18, QImage::Format_RGB32);
    thumbnail.fill(Qt::blue);
    const auto project = SnapTray::RecordingProjects::create(dir.filePath(name), false, {}, thumbnail, 65000, savedPath);
    return project ? project->dir : QString();
}

} // namespace

// #226: the Library window browses screenshots and editable recording
// projects in one place, with actions and delete consequences per kind.
class tst_LibraryWindow : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void sectionsAndCounts();
    void recoveryRequiresCurrentConfirmation();
    void navigateAndPreviewAcrossViews();
    void escapeDismissesSortBeforeWindow();
    void keyboardContextMenuAndSafeDelete();
    void emptyActions();
    void showSectionOpensRecordings();
    void screenshotActions();
    void resultOnlyOpensAsPin()
    {
        m_window.reset();
        QVERIFY(!writeScreenshot(QDateTime::currentDateTime(), true).isEmpty());
        PinWindowManager pins;
        auto cleanupWindow = qScopeGuard([this] { m_window.reset(); });
        int edits = 0;
        m_window = std::make_unique<QmlHistoryWindow>(&pins, [&](const QString&) { ++edits; return false; });
        m_window->showSection(LibraryModel::Screenshots);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window->view()));
        QTRY_VERIFY(m_window->view()->activeFocusItem());
        QTRY_COMPARE(library()->rowCount(), 2);
        select(library()->keyAt(0));
        QVERIFY(root()->property("resultOnly").toBool());
        QVERIFY(!item("libraryAction_edit")->isEnabled());
        QVERIFY(item("libraryAction_pin")->isEnabled());
        QTest::keyClick(m_window->view(), Qt::Key_Return);
        QTRY_COMPARE(pins.windowCount(), 1);
        QCOMPARE(edits, 0);
        pins.closeAllWindows();
    }
    void recordingActions();
    void deleteScreenshotAsksFirst();
    void deleteProjectAsksFirst();
    void deleteDefaultsToCancel_data();
    void deleteDefaultsToCancel();
    void escapeCancelsConfirmation();
    void privacyAndRetentionNote();
    void reopeningRefreshesRetentionNote();
    void busyProjectCannotOpenOrDelete();
    void responsiveSectionsAndInspector();
    void narrowLayoutReachesSmartFolders();
    void reopeningClearsPendingDelete();
    void openingInPreviewCancelsPendingDelete();
    void cancelledDeleteReturnsFocus();
    void itemsAndSectionsReadTheirSelection();
    void solidSurfacesAndSelectionCue();
    void projectThumbnailRefreshesVisibleImage();

private:
    QQuickItem* item(const char* name) const;
    QObject* root() const { return m_window->view()->rootObject(); }
    LibraryModel* library() const { return m_window->libraryModel(); }
    void select(const QString& key);
    void click(const char* name);
    void checkMore(const QStringList& expected, bool chooseDelete = false);

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<QmlHistoryWindow> m_window;
    QString m_shotDir;
    QString m_project;
    QString m_savedProject;
    int m_savedCleanupDays = 0;
    bool m_savedKeep = false;
};

void tst_LibraryWindow::init()
{
    QTest::failOnWarning(QRegularExpression(".*HistoryWindow.qml:.*(TypeError|ReferenceError):.*"));
    m_dir = std::make_unique<QTemporaryDir>();
    qputenv("SNAPTRAY_HISTORY_DIR", m_dir->filePath(QStringLiteral("history")).toLocal8Bit());
    SnapTray::RecordingProjects::setRootForTests(m_dir->filePath(QStringLiteral("projects")));
    auto& settings = RecordingSettingsManager::instance();
    m_savedCleanupDays = settings.projectCleanupDays();
    m_savedKeep = settings.keepProjects();
    settings.setProjectCleanupDays(30);
    settings.setKeepProjects(true);
    m_shotDir = writeScreenshot(QDateTime::currentDateTime().addDays(-1));
    m_project = writeProject(*m_dir, QStringLiteral("a.mp4"), QString());
    const QString saved = m_dir->filePath(QStringLiteral("saved-b.mp4"));
    QFile savedFile(saved);
    QVERIFY(savedFile.open(QIODevice::WriteOnly));
    savedFile.close();
    QTest::qWait(5);
    m_savedProject = writeProject(*m_dir, QStringLiteral("b.mp4"), saved);
    QVERIFY(!m_shotDir.isEmpty() && !m_project.isEmpty() && !m_savedProject.isEmpty());

    m_window = std::make_unique<QmlHistoryWindow>(nullptr, [](const QString&) { return false; });
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window->view()));
    m_window->view()->resize(kWideTestSize);
    QTRY_COMPARE(m_window->view()->rootObject()->width(), kWideTestSize.width());
    QTRY_VERIFY(m_window->view()->activeFocusItem());
}

void tst_LibraryWindow::cleanup()
{
    m_window.reset();
    auto& settings = RecordingSettingsManager::instance();
    settings.setProjectCleanupDays(m_savedCleanupDays);
    settings.setKeepProjects(m_savedKeep);
    SnapTray::RecordingProjects::setRootForTests(QString());
    qunsetenv("SNAPTRAY_HISTORY_DIR");
    m_dir.reset();
}

QQuickItem* tst_LibraryWindow::item(const char* name) const
{
    // Repeater delegates are in the visual tree, not always QObject children.
    const QString wanted = QString::fromLatin1(name);
    std::function<QQuickItem*(QQuickItem*)> walk = [&](QQuickItem* node) -> QQuickItem* {
        if (node->objectName() == wanted) return node;
        for (QQuickItem* child : node->childItems())
            if (QQuickItem* found = walk(child)) return found;
        return nullptr;
    };
    QQuickItem* found = walk(qobject_cast<QQuickItem*>(root()));
    if (!found) qWarning() << "no item" << wanted;
    return found;
}

void tst_LibraryWindow::select(const QString& key)
{
    QMetaObject::invokeMethod(root(), "selectKey", Q_ARG(QVariant, key));
    QCOMPARE(root()->property("selectedKey").toString(), key);
}

void tst_LibraryWindow::click(const char* name)
{
    QQuickItem* button = item(name);
    QVERIFY2(button, name);
    QVERIFY2(button->isVisible(), name);
    QVERIFY2(button->property("enabledButton").toBool(), name);
    QMetaObject::invokeMethod(button, "clicked");
}

void tst_LibraryWindow::checkMore(const QStringList& expected, bool chooseDelete)
{
    // Keep the pointer off the menu while checking keyboard selection.
    QTest::mouseMove(m_window->view(), QPoint(4, 4));
    click("libraryMore");
    auto* menu = root()->findChild<QObject*>("libraryContextMenu");
    QVERIFY(menu);
    QTRY_VERIFY(menu->property("opened").toBool());
    const auto actions = menu->property("model").value<QJSValue>().toVariant().toList();
    QStringList ids;
    for (const auto& action : actions) {
        const auto id = action.toMap().value("id").toString();
        if (!id.isEmpty()) ids.append(id);
    }
    QCOMPARE(ids, expected);
    if (chooseDelete) {
        QTest::keyClick(m_window->view(), Qt::Key_End);
        QCOMPARE(menu->property("selectedIndex").toInt(), actions.size() - 1);
        QTest::keyClick(m_window->view(), Qt::Key_Return);
    } else {
        QTest::keyClick(m_window->view(), Qt::Key_Escape);
    }
    QTRY_VERIFY(!menu->property("visible").toBool());
}

// #248: items were list items, which Qt exposes on macOS as static text
// without a selected state, and sections reported selection as a 0/1 value.
// Items read as one-of-many choices, sections as tabs, and the view toggle
// says which view is shown.
void tst_LibraryWindow::itemsAndSectionsReadTheirSelection()
{
    QAccessibleInterface* all = QAccessible::queryAccessibleInterface(item("librarySection_all"));
    QAccessibleInterface* recordings = QAccessible::queryAccessibleInterface(item("librarySection_recordings"));
    QVERIFY(all && recordings);
    QCOMPARE(all->role(), QAccessible::PageTab);
    QVERIFY(all->state().checked);
    QVERIFY(!recordings->state().checked);

    QList<QAccessibleInterface*> entries;
    QAccessibleInterface* gridView = nullptr;
    QAccessibleInterface* listView = nullptr;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* node) {
        if (!node->isVisible()) return;
        if (QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(node)) {
            const QString name = accessible->text(QAccessible::Name);
            if (name == QStringLiteral("Grid view")) gridView = accessible;
            else if (name == QStringLiteral("List view")) listView = accessible;
            else if (accessible->role() == QAccessible::RadioButton) entries << accessible;
        }
        for (QQuickItem* child : node->childItems()) walk(child);
    };
    walk(qobject_cast<QQuickItem*>(root()));
    QCOMPARE(entries.size(), library()->rowCount());
    QVERIFY(gridView && listView);
    QVERIFY(gridView->state().checked);
    QVERIFY(!listView->state().checked);

    auto* project = item(QByteArray("libraryCard_" + m_project.toUtf8()).constData());
    QVERIFY(project);
    auto* accessible = QAccessible::queryAccessibleInterface(project);
    QVERIFY(accessible);
    const QString description = accessible->text(QAccessible::Description);
    QVERIFY(description.contains(QStringLiteral("1:05")));
    QVERIFY(description.contains(project->property("detailText").toString()));
    QVERIFY(!project->property("gridSummary").toString().contains(QStringLiteral("1:05")));

    select(library()->keyAt(0));
    int checked = 0;
    QAccessibleInterface* unselected = nullptr;
    for (QAccessibleInterface* entry : entries) {
        QVERIFY(entry->state().checkable);
        if (entry->state().checked) ++checked;
        else unselected = entry;
    }
    QCOMPARE(checked, 1);
    QVERIFY(unselected);
    const QString before = root()->property("selectedKey").toString();
    unselected->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    QTRY_VERIFY(root()->property("selectedKey").toString() != before);
    QTRY_VERIFY(unselected->state().checked);

    // List mode: rows read the same way, and List view becomes the choice.
    root()->setProperty("listMode", true);
    const auto collect = [&] {
        entries.clear();
        gridView = nullptr;
        listView = nullptr;
        walk(qobject_cast<QQuickItem*>(root()));
    };
    QTRY_VERIFY([&] { collect(); return entries.size() == library()->rowCount(); }());
    QVERIFY(gridView && listView);
    QVERIFY(!gridView->state().checked);
    QVERIFY(listView->state().checked);

    const QString listBefore = root()->property("selectedKey").toString();
    checked = 0;
    unselected = nullptr;
    for (QAccessibleInterface* entry : entries) {
        QCOMPARE(entry->role(), QAccessible::RadioButton);
        QVERIFY(entry->state().checkable);
        if (entry->state().checked) ++checked;
        else unselected = entry;
    }
    QCOMPARE(checked, 1);
    QVERIFY(unselected);
    unselected->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    QTRY_VERIFY(root()->property("selectedKey").toString() != listBefore);
    QTRY_VERIFY(unselected->state().checked);
}

void tst_LibraryWindow::emptyActions()
{
    QVERIFY(!item("libraryEmptyAction"));
    QMetaObject::invokeMethod(root(), "showSmartFolder", Q_ARG(QVariant, 2));
    QTRY_VERIFY(item("libraryEmptyAction"));
    QVERIFY(item("libraryEmptyAction"));
    QVERIFY(QMetaObject::invokeMethod(item("libraryEmptyAction"), "clicked"));
    QTRY_COMPARE(library()->source(), int(LibraryModel::AllCaptures));
    QTRY_COMPARE(library()->rowCount(), 3);

    m_window.reset();
    qputenv("SNAPTRAY_HISTORY_DIR", m_dir->filePath("empty-history").toLocal8Bit());
    SnapTray::RecordingProjects::setRootForTests(m_dir->filePath("empty-projects"));
    RecordingSettingsManager::instance().setKeepProjects(false);
    m_window = std::make_unique<QmlHistoryWindow>(nullptr, [](const QString&) { return false; });
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window->view()));
    QSignalSpy capture(m_window.get(), &QmlHistoryWindow::captureRequested);
    QSignalSpy settings(m_window.get(), &QmlHistoryWindow::recordingSettingsRequested);
    QTRY_VERIFY(item("libraryEmptyAction"));
    item("libraryEmptyAction")->forceActiveFocus();
    QTest::keyClick(m_window->view(), Qt::Key_Return);
    QCOMPARE(capture.size(), 1);
    root()->setProperty("recordingSupported", true);
    m_window->showSection(LibraryModel::Recordings);
    QVERIFY(item("libraryEmptyAction"));
    QVERIFY(QMetaObject::invokeMethod(item("libraryEmptyAction"), "clicked"));
    QCOMPARE(settings.size(), 1);
    QVERIFY(!RecordingSettingsManager::instance().keepProjects());
    root()->setProperty("recordingSupported", false);
    QVERIFY(item("libraryEmptyAction"));
    QVERIFY(QMetaObject::invokeMethod(item("libraryEmptyAction"), "clicked"));
    QCOMPARE(settings.size(), 1);
    QCOMPARE(library()->source(), int(LibraryModel::AllCaptures));
}

void tst_LibraryWindow::keyboardContextMenuAndSafeDelete()
{
    auto* view = m_window->view();
    select(m_savedProject);
    QTest::keyClick(view, Qt::Key_F10, Qt::ShiftModifier);
    auto* menu = root()->findChild<QObject*>("libraryContextMenu");
    QVERIFY(menu);
    QTRY_VERIFY(menu->property("opened").toBool());
    QCOMPARE(menu->property("selectedIndex").toInt(), 0);
    QTest::keyClick(view, Qt::Key_End);
    const auto last = menu->property("selectedIndex").toInt();
    QVERIFY(last > 1);
    QTest::keyClick(view, Qt::Key_Up);
    QCOMPARE(menu->property("selectedIndex").toInt(), last - 2); // separator
    QTest::keyClick(view, Qt::Key_Home);
    QCOMPARE(menu->property("selectedIndex").toInt(), 0);
    QTest::keyClick(view, Qt::Key_Up);
    QCOMPARE(menu->property("selectedIndex").toInt(), last);
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTRY_VERIFY(item("libraryConfirmCancel")->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Return);
    QVERIFY(!root()->property("confirming").toBool());
    QVERIFY(QFileInfo::exists(m_savedProject));
    QTest::keyClick(view, Qt::Key_Menu);
    QTRY_VERIFY(menu->property("opened").toBool());
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!root()->property("popupVisible").toBool());
    QVERIFY(m_window->isVisible());
}

void tst_LibraryWindow::escapeDismissesSortBeforeWindow()
{
    auto* sort = item("librarySort");
    QVERIFY(sort);
    QTest::mouseClick(m_window->view(), Qt::LeftButton, Qt::NoModifier,
                      sort->mapToScene(sort->boundingRect().center()).toPoint());
    QTRY_VERIFY(root()->property("popupVisible").toBool());
    QTest::keyClick(m_window->view(), Qt::Key_Escape);
    QTRY_VERIFY(!root()->property("popupVisible").toBool());
    QVERIFY(m_window->isVisible());
}

void tst_LibraryWindow::navigateAndPreviewAcrossViews()
{
    auto* view = m_window->view();
    QCOMPARE(library()->rowCount(), 3);
    auto* grid = item("libraryGrid");
    QVERIFY(grid);
    QTRY_COMPARE(grid->property("columns").toInt(), 3);
    const auto moveTo = [&](Qt::Key key, int index) {
        QTest::keyClick(view, key);
        QTRY_COMPARE(root()->property("selectedKey").toString(), library()->keyAt(index));
        QCOMPARE(root()->property("selectedIndex").toInt(), index);
    };
    moveTo(Qt::Key_Home, 0);
    moveTo(Qt::Key_Right, 1);
    moveTo(Qt::Key_Right, 2); // cross the date heading
    moveTo(Qt::Key_Left, 1);
    moveTo(Qt::Key_Down, 2); // incomplete last row
    moveTo(Qt::Key_Up, 0);
    moveTo(Qt::Key_End, 2);
    root()->setProperty("listMode", true);
    QTRY_VERIFY(item("libraryListView"));
    QCOMPARE(root()->property("selectedKey").toString(), library()->keyAt(2));
    moveTo(Qt::Key_Up, 1);
    moveTo(Qt::Key_PageDown, 2);
    moveTo(Qt::Key_PageUp, 0);

    QSignalSpy opened(m_window.get(), &QmlHistoryWindow::openProjectRequested);
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_VERIFY(root()->property("popupVisible").toBool());
    auto* image = root()->findChild<QQuickItem*>("libraryPreviewImage");
    QVERIFY(image);
    QTRY_COMPARE(image->property("status").toInt(), 1); // Image.Ready
    moveTo(Qt::Key_Down, 1);
    QTRY_COMPARE(image->property("source").toUrl(), library()->roleAt(1, "thumbnailUrl").toUrl());
    QTest::keyClick(view, Qt::Key_Delete);
    QVERIFY(!root()->property("confirming").toBool());
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!root()->property("popupVisible").toBool());
    QVERIFY(m_window->isVisible());
    QVERIFY(opened.isEmpty());
    root()->setProperty("listMode", false);
    QTRY_VERIFY(item("libraryGrid"));
    QCOMPARE(root()->property("selectedKey").toString(), library()->keyAt(1));

    QTest::keyClick(view, Qt::Key_Space);
    QTRY_VERIFY(root()->property("popupVisible").toBool());
    m_window->showSection(LibraryModel::Screenshots);
    QTRY_VERIFY_WITH_TIMEOUT(!root()->property("popupVisible").toBool(), 1000);
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_VERIFY(root()->property("popupVisible").toBool());
    view->close();
    m_window->show();
    QTRY_VERIFY(!root()->property("popupVisible").toBool());
    QVERIFY(opened.isEmpty());
}

void tst_LibraryWindow::sectionsAndCounts()
{
    QCOMPARE(m_window->view()->title(), QStringLiteral("Library"));
    QCOMPARE(library()->source(), int(LibraryModel::AllCaptures));
    QCOMPARE(library()->rowCount(), 3);
    QCOMPARE(item("librarySection_all")->property("countLabel").toString(), QStringLiteral("3"));
    QCOMPARE(item("librarySection_screenshots")->property("countLabel").toString(), QStringLiteral("1"));
    QCOMPARE(item("librarySection_recordings")->property("countLabel").toString(), QStringLiteral("2"));

    QMetaObject::invokeMethod(item("librarySection_recordings"), "clicked");
    QCOMPARE(library()->source(), int(LibraryModel::Recordings));
    QCOMPARE(library()->rowCount(), 2);
    QCOMPARE(item("libraryTitle")->property("text").toString(), QStringLiteral("Recordings"));
    QVERIFY(item("librarySection_recordings")->property("active").toBool());

    // Smart folders live in the screenshot filter at every width.
    QMetaObject::invokeMethod(item("librarySection_screenshots"), "clicked");
    QMetaObject::invokeMethod(item("libraryNarrowFilter"), "activated", Q_ARG(int, 2));
    QCOMPARE(library()->source(), int(LibraryModel::Screenshots));
    QCOMPARE(item("libraryTitle")->property("text").toString(), QStringLiteral("Large Files"));
}

void tst_LibraryWindow::recoveryRequiresCurrentConfirmation()
{
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    QSKIP("Requires a native video probe without an interactive dependency installer");
#endif
    const auto dir = QDir(SnapTray::RecordingProjects::root()).filePath("recover-test");
    QVERIFY(QDir().mkpath(dir));
    const auto path = dir + "/recording.mp4";
    QVERIFY(QFile::copy(QFINDTESTDATA("../Video/fixtures/frame-gap.mp4"), path));
    m_window->refreshProjects();
    select(dir);
    QSignalSpy opened(m_window.get(), &QmlHistoryWindow::openProjectRequested);
    click("libraryAction_open");
    auto* popup = root()->findChild<QObject*>("libraryRecoveryConfirmation");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    QTest::keyClick(m_window->view(), Qt::Key_Return); // safe default
    QTRY_VERIFY(!popup->property("visible").toBool());
    QCOMPARE(opened.count(), 0);
    QCOMPARE(library()->recordingCount(), 3);

    click("libraryAction_open");
    QTRY_VERIFY(popup->property("opened").toBool());
    QFile keys(path + ".keys.jsonl");
    QVERIFY(keys.open(QIODevice::WriteOnly));
    keys.close();
    auto* confirm = popup->findChild<QObject*>("libraryRecover");
    QVERIFY(confirm);
    QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
    QTRY_VERIFY(!item("libraryRecoveryStatus")->property("text").toString().isEmpty());
    QTRY_VERIFY(!item("libraryRecoveryStatus")->property("text").toString().contains("Checking"));
    QCOMPARE(opened.count(), 0);
    QCOMPARE(library()->recordingCount(), 3);

    click("libraryAction_open");
    QTRY_VERIFY(popup->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
    QTRY_COMPARE(opened.count(), 1);
    const auto recovered = SnapTray::RecordingProjects::load(opened.first().first().toString());
    QVERIFY(recovered);
    QCOMPARE(recovered->recoveredFromProjectId, QStringLiteral("recover-test"));
    QVERIFY(!QFileInfo::exists(recovered->videoPath() + ".keys.jsonl"));
    QVERIFY(keys.exists());
}

void tst_LibraryWindow::showSectionOpensRecordings()
{
    m_window->showSection(LibraryModel::Recordings);
    QCOMPARE(library()->source(), int(LibraryModel::Recordings));
    QCOMPARE(item("libraryTitle")->property("text").toString(), QStringLiteral("Recordings"));
}

void tst_LibraryWindow::screenshotActions()
{
    int shotRow = -1;
    for (int i = 0; i < library()->rowCount(); ++i)
        if (library()->kindAt(i) == LibraryModel::Screenshot) shotRow = i;
    QVERIFY(shotRow >= 0);
    select(library()->keyAt(shotRow));
    QCOMPARE(library()->kindAt(root()->property("selectedIndex").toInt()), int(LibraryModel::Screenshot));
    QCOMPARE(item("librarySelectionLabel")->property("text").toString(), QStringLiteral("Screenshot selected"));
    for (const char* name : {"libraryAction_edit", "libraryAction_pin", "libraryAction_copy"})
        QVERIFY2(item(name)->isVisible(), name);
    checkMore({"save", "export", "delete"});
    click("libraryDetails");
    auto* details = root()->findChild<QQuickItem*>("libraryPreviewDetails");
    QVERIFY(details);
    QTRY_COMPARE(details->property("text").toString(),
                 library()->data(library()->index(shotRow), LibraryModel::DetailTextRole).toString());
}

void tst_LibraryWindow::recordingActions()
{
    select(m_project);
    QCOMPARE(item("librarySelectionLabel")->property("text").toString(), QStringLiteral("Editable project selected"));
    for (const char* name : {"libraryAction_open", "libraryAction_showSaved"})
        QVERIFY2(item(name)->isVisible(), name);
    checkMore({"showFolder", "deleteProject"});
    // Never saved: nothing to show.
    QVERIFY(!item("libraryAction_showSaved")->property("enabledButton").toBool());
    select(m_savedProject);
    QVERIFY(item("libraryAction_showSaved")->property("enabledButton").toBool());

    QSignalSpy open(m_window.get(), &QmlHistoryWindow::openProjectRequested);
    click("libraryAction_open");
    QCOMPARE(open.count(), 1);
    QCOMPARE(open.first().first().toString(), m_savedProject);
}

void tst_LibraryWindow::deleteScreenshotAsksFirst()
{
    library()->setSource(LibraryModel::Screenshots);
    select(library()->keyAt(0));
    checkMore({"save", "export", "delete"}, true);
    QVERIFY(item("libraryConfirmStrip")->isVisible());
    QVERIFY(item("libraryConfirmText")->property("text").toString().contains(QStringLiteral("Files you saved from it stay")));
    for (const char* name : {"libraryConfirmDelete", "libraryConfirmCancel"}) {
        auto* button = item(name);
        QVERIFY2(button, name);
        auto* label = button->findChild<QQuickItem*>(QStringLiteral("historyActionLabel"));
        QVERIFY2(label, name);
        QTRY_VERIFY2(qAbs(label->mapToItem(button, label->boundingRect().center()).x()
                          - button->boundingRect().center().x()) <= 0.5, name);
    }
    QVERIFY(QFileInfo::exists(m_shotDir));
    click("libraryConfirmCancel");
    QVERIFY(!item("libraryConfirmStrip")->isVisible());
    QVERIFY(QFileInfo::exists(m_shotDir));

    checkMore({"save", "export", "delete"}, true);
    click("libraryConfirmDelete");
    QTRY_VERIFY(!QFileInfo::exists(m_shotDir));
    QCOMPARE(library()->screenshotCount(), 0);
    QVERIFY(!item("libraryConfirmStrip")->isVisible());
}

void tst_LibraryWindow::deleteProjectAsksFirst()
{
    select(m_project);
    checkMore({"showFolder", "deleteProject"}, true);
    QVERIFY(item("libraryConfirmText")->property("text").toString().contains(QStringLiteral("full recording")));
    QVERIFY(QFileInfo::exists(m_project));
    // A change of selection cancels.
    select(m_savedProject);
    QVERIFY(!item("libraryConfirmStrip")->isVisible());
    select(m_project);
    checkMore({"showFolder", "deleteProject"}, true);
    click("libraryConfirmDelete");
    QVERIFY(!QFileInfo::exists(m_project));
    QVERIFY(QFileInfo::exists(m_savedProject));
    QCOMPARE(library()->recordingCount(), 1);
}

void tst_LibraryWindow::deleteDefaultsToCancel_data()
{
    QTest::addColumn<Qt::TabFocusBehavior>("tabPolicy");
    QTest::newRow("all controls") << Qt::TabFocusAllControls;
    QTest::newRow("text controls only") << Qt::TabFocusTextControls;
}

void tst_LibraryWindow::deleteDefaultsToCancel()
{
    QFETCH(Qt::TabFocusBehavior, tabPolicy);
    auto* hints = QGuiApplication::styleHints();
    const auto previous = hints->tabFocusBehavior();
    const auto restore = qScopeGuard([=] { hints->setTabFocusBehavior(previous); });
    hints->setTabFocusBehavior(tabPolicy);
    select(m_project);
    auto* view = m_window->view();
    for (const auto key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Space}) {
        QTest::keyClick(view, Qt::Key_Delete);
        QTRY_VERIFY(item("libraryConfirmCancel")->hasActiveFocus());
        QTest::keyClick(view, key);
        QVERIFY(!item("libraryConfirmStrip")->isVisible());
        QVERIFY(QFileInfo::exists(m_project));
    }

    QTest::keyClick(view, Qt::Key_Delete);
    QTRY_VERIFY(item("libraryConfirmCancel")->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Tab, Qt::ShiftModifier);
    QTRY_VERIFY(item("libraryConfirmDelete")->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Tab);
    QTRY_VERIFY(item("libraryConfirmCancel")->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Backtab);
    QTRY_VERIFY(item("libraryConfirmDelete")->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY(!QFileInfo::exists(m_project));
    QVERIFY(QFileInfo::exists(m_savedProject));
}

void tst_LibraryWindow::escapeCancelsConfirmation()
{
    select(m_project);
    checkMore({"showFolder", "deleteProject"}, true);
    QVERIFY(item("libraryConfirmStrip")->isVisible());
    QTest::keyClick(m_window->view(), Qt::Key_Escape);
    QVERIFY(!item("libraryConfirmStrip")->isVisible());
    QVERIFY(m_window->isVisible());
    QVERIFY(QFileInfo::exists(m_project));
    // Without a confirmation, Esc closes the window as before.
    QTest::keyClick(m_window->view(), Qt::Key_Escape);
    QTRY_VERIFY(!m_window->isVisible());
}

void tst_LibraryWindow::privacyAndRetentionNote()
{
    library()->setSource(LibraryModel::Screenshots);
    QVERIFY(!item("libraryProjectNote")->isVisible());
    library()->setSource(LibraryModel::Recordings);
    QVERIFY(item("libraryProjectNote")->isVisible());
    const QString note = item("libraryProjectNoteText")->property("text").toString();
    QVERIFY2(note.contains(QStringLiteral("including anything you blurred or cropped out")), qPrintable(note));
    QVERIFY2(note.contains(QStringLiteral("30 days")), qPrintable(note));
}

// Review: the window outlives a close, so its note must follow Settings
// changes made while it was closed.
void tst_LibraryWindow::reopeningRefreshesRetentionNote()
{
    library()->setSource(LibraryModel::Recordings);
    QVERIFY(item("libraryProjectNoteText")->property("text").toString().contains(QStringLiteral("30 days")));
    m_window->view()->close();
    QTRY_VERIFY(!m_window->isVisible());
    RecordingSettingsManager::instance().setProjectCleanupDays(14);
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window->view()));
    const QString note = item("libraryProjectNoteText")->property("text").toString();
    QVERIFY2(note.contains(QStringLiteral("14 days")), qPrintable(note));
}

void tst_LibraryWindow::busyProjectCannotOpenOrDelete()
{
    m_window->setOpenProjectDir(m_project);
    select(m_project);
    QVERIFY(!item("libraryAction_open")->property("enabledButton").toBool());
    checkMore({"showFolder"});
    m_window->setOpenProjectDir(QString());
    select(m_project);
    QVERIFY(item("libraryAction_open")->property("enabledButton").toBool());
}

void tst_LibraryWindow::responsiveSectionsAndInspector()
{
    QVERIFY(item("librarySectionRow")->isVisible());
    QVERIFY(!item("libraryInspector")->isVisible());
    const auto gridWidth = item("libraryGrid")->width();
    click("libraryInspectorToggle");
    QTRY_VERIFY(item("libraryInspector")->isVisible());
    QCOMPARE(item("libraryGrid")->width(), gridWidth);
    QTest::keyClick(m_window->view(), Qt::Key_Escape);
    QTRY_VERIFY(!item("libraryInspector")->isVisible());
    QVERIFY(m_window->isVisible());
    QVERIFY(m_window->view()->minimumWidth() <= 640);
    m_window->view()->resize(700, 700);
    QTRY_COMPARE(m_window->view()->rootObject()->width(), 700);
    QTRY_VERIFY(item("librarySectionRow")->isVisible());
    QCOMPARE(item("libraryGrid")->property("columns").toInt(), 2);

    // The narrow row's sections read as tabs with the current one checked (#248).
    QAccessibleInterface* all = QAccessible::queryAccessibleInterface(item("librarySection_all"));
    QAccessibleInterface* recordings =
        QAccessible::queryAccessibleInterface(item("librarySection_recordings"));
    QVERIFY(all && recordings);
    QCOMPARE(all->role(), QAccessible::PageTab);
    QCOMPARE(recordings->role(), QAccessible::PageTab);
    QVERIFY(all->state().checked);
    QVERIFY(!recordings->state().checked);

    QMetaObject::invokeMethod(item("librarySection_recordings"), "clicked");
    QCOMPARE(library()->source(), int(LibraryModel::Recordings));
    QTRY_VERIFY(recordings->state().checked);
    QVERIFY(!all->state().checked);
}

// Review: the narrow layout keeps the smart folders (spec: a Filter menu).
void tst_LibraryWindow::narrowLayoutReachesSmartFolders()
{
    m_window->view()->resize(700, 700);
    QTRY_COMPARE(m_window->view()->rootObject()->width(), 700);
    QTRY_VERIFY(item("librarySectionRow")->isVisible());
    QVERIFY(item("libraryNarrowFilter"));
    QVERIFY(!item("libraryNarrowFilter")->isVisible());
    QMetaObject::invokeMethod(item("librarySection_screenshots"), "clicked");
    QVERIFY(item("libraryNarrowFilter")->isVisible());
    QMetaObject::invokeMethod(item("libraryNarrowFilter"), "activated", Q_ARG(int, 2));
    QCOMPARE(item("libraryTitle")->property("text").toString(), QStringLiteral("Large Files"));
    QCOMPARE(library()->source(), int(LibraryModel::Screenshots));
}

// Review: a delete left pending when the window closed does not come back.
void tst_LibraryWindow::reopeningClearsPendingDelete()
{
    select(m_project);
    checkMore({"showFolder", "deleteProject"}, true);
    QVERIFY(item("libraryConfirmStrip")->isVisible());
    m_window->view()->close();
    QTRY_VERIFY(!m_window->isVisible());
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window->view()));
    QVERIFY(!item("libraryConfirmStrip")->isVisible());
    QVERIFY(QFileInfo::exists(m_project));
}

// Review: a project opened in the preview while its delete is pending cannot
// be deleted, so the question goes away instead of doing nothing.
void tst_LibraryWindow::openingInPreviewCancelsPendingDelete()
{
    select(m_project);
    checkMore({"showFolder", "deleteProject"}, true);
    QVERIFY(item("libraryConfirmStrip")->isVisible());
    m_window->setOpenProjectDir(m_project);
    QTRY_VERIFY(!item("libraryConfirmStrip")->isVisible());
    QVERIFY(QFileInfo::exists(m_project));
}

// Review: a selection or section change that drops the question also takes
// keyboard focus back from the hidden confirmation, so Return opens the new
// selection instead of confirming nothing.
void tst_LibraryWindow::cancelledDeleteReturnsFocus()
{
    auto* rootItem = qobject_cast<QQuickItem*>(root());
    QVERIFY(rootItem);

    select(m_project);
    checkMore({"showFolder", "deleteProject"}, true);
    QTRY_VERIFY(item("libraryConfirmCancel")->hasActiveFocus());
    select(m_savedProject);
    QVERIFY(!item("libraryConfirmStrip")->isVisible());
    QVERIFY(!item("libraryConfirmCancel")->hasActiveFocus());
    QVERIFY(rootItem->hasActiveFocus());
    QSignalSpy open(m_window.get(), &QmlHistoryWindow::openProjectRequested);
    QTest::keyClick(m_window->view(), Qt::Key_Return);
    QCOMPARE(open.count(), 1);
    QCOMPARE(open.first().first().toString(), m_savedProject);

    // Changing sections does the same.
    select(m_project);
    checkMore({"showFolder", "deleteProject"}, true);
    QTRY_VERIFY(item("libraryConfirmCancel")->hasActiveFocus());
    QMetaObject::invokeMethod(item("librarySection_screenshots"), "clicked");
    QVERIFY(!item("libraryConfirmStrip")->isVisible());
    QVERIFY(rootItem->hasActiveFocus());
    QVERIFY(QFileInfo::exists(m_project));
}

// #249: the Library is a solid work surface like the recording editor and
// Settings: no glass or panel surface, opaque sidebar and command bar, and a
// selection shown by a light fill plus a heavier edge, not color alone.
void tst_LibraryWindow::solidSurfacesAndSelectionCue()
{
    std::function<void(QQuickItem*)> noGlass = [&](QQuickItem* node) {
        const QByteArray type = node->metaObject()->className();
        QVERIFY2(!type.startsWith("GlassSurface") && !type.startsWith("PanelSurface"), type.constData());
        for (QQuickItem* child : node->childItems()) noGlass(child);
    };
    noGlass(qobject_cast<QQuickItem*>(root()));

    for (const char* name : {"libraryHeader", "libraryCommandBar"}) {
        QQuickItem* surface = item(name);
        QVERIFY2(surface, name);
        QCOMPARE(surface->property("color").value<QColor>().alphaF(), 1.0);
        QCOMPARE(surface->property("radius").toReal(), 0.0);
    }

    const auto cardBorder = [&](const QString& key) {
        QQuickItem* card = item(QByteArray("libraryCard_" + key.toUtf8()).constData());
        return card ? card->property("border").value<QObject*>()->property("width").toReal() : -1.0;
    };
    select(m_project);
    QTRY_VERIFY(cardBorder(m_project) > cardBorder(m_savedProject));
    QVERIFY(cardBorder(m_savedProject) > 0);
    QQuickItem* selected = item(QByteArray("libraryCard_" + m_project.toUtf8()).constData());
    QVERIFY(selected->property("radius").toReal() <= 8);
}

// Exercise the displayed QML Image, including invalidation before completion.
void tst_LibraryWindow::projectThumbnailRefreshesVisibleImage()
{
    m_window->showSection(LibraryModel::Recordings);
    root()->setProperty("listMode", false);
    auto project = SnapTray::RecordingProjects::load(m_project);
    QVERIFY(project);
    const QByteArray cardName = (QStringLiteral("libraryCard_") + m_project).toUtf8();
    const auto previewImage = [&]() -> QQuickItem* {
        QQuickItem* card = item(cardName.constData());
        if (!card) return nullptr;
        const auto find = [&](const auto& self, QQuickItem* node) -> QQuickItem* {
            if (node->metaObject()->indexOfProperty("source") >= 0
                && node->metaObject()->indexOfProperty("status") >= 0) return node;
            for (QQuickItem* child : node->childItems())
                if (auto* result = self(self, child)) return result;
            return nullptr;
        };
        return find(find, card);
    };
    QTRY_VERIFY(previewImage() && previewImage()->property("status").toInt() == 1); // Image.Ready
    const auto displayedCenter = [&]() -> QColor {
        QQuickItem* preview = previewImage();
        if (!preview) return {};
        const QImage shot = m_window->view()->grabWindow();
        if (shot.isNull()) return {};
        const QPointF center = preview->mapToScene(QPointF(preview->width() / 2, preview->height() / 2));
        return shot.pixelColor(qRound(center.x() * shot.width() / m_window->view()->width()),
                               qRound(center.y() * shot.height() / m_window->view()->height()));
    };
    QTRY_COMPARE(displayedCenter(), QColor(Qt::blue));
    select(m_project);
    QTest::keyClick(m_window->view(), Qt::Key_Space);
    auto* large = root()->findChild<QQuickItem*>("libraryPreviewImage");
    QVERIFY(large);
    QTRY_COMPARE(large->property("status").toInt(), 1);
    const QString oldUrl = project->thumbnailUrl();
    QCOMPARE(large->property("source").toUrl(), QUrl(oldUrl));
    SnapTray::PreviewEditState state;
    state.redaction.masks.push_back({QRect(0, 0, 32, 18), 0, -1, SnapTray::RedactionMask::Style::Solid});
    QVERIFY(SnapTray::RecordingProjects::update(*project, SnapTray::RecordingRecipe::toJson(state, {}), {}));
    QTRY_VERIFY(previewImage() && previewImage()->property("source").toUrl().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(large->property("source").toUrl().isEmpty(), 1000);
    QTRY_COMPARE(large->property("status").toInt(), 0); // Image.Null
    QTest::keyClick(m_window->view(), Qt::Key_Escape);
    QTRY_VERIFY(!root()->property("popupVisible").toBool());
    QTRY_VERIFY(displayedCenter() != QColor(Qt::blue));
    QTest::keyClick(m_window->view(), Qt::Key_Space);
    QTRY_VERIFY(root()->property("popupVisible").toBool());
    QVERIFY(large->property("source").toUrl().isEmpty());
    // The renderer's pixel correctness is covered by RecordingPreviewExport;
    // this check isolates QML image refresh and its cached URL.
    QImage masked(32, 18, QImage::Format_RGB32);
    masked.fill(Qt::black);
    QVERIFY(SnapTray::RecordingProjects::publishThumbnail(*project, masked));
    QVERIFY(project->thumbnailUrl() != oldUrl);
    QTRY_VERIFY(previewImage() && previewImage()->property("status").toInt() == 1);
    QTRY_COMPARE(large->property("source").toUrl(), QUrl(project->thumbnailUrl()));
    QTRY_COMPARE(large->property("status").toInt(), 1);
    QTest::keyClick(m_window->view(), Qt::Key_Space);
    QTRY_VERIFY(!root()->property("popupVisible").toBool());
    QTRY_COMPARE(displayedCenter(), QColor(Qt::black));
    const QString evidence = qEnvironmentVariable("SNAPTRAY_PROJECT_THUMBNAIL_EVIDENCE");
    if (!evidence.isEmpty()) QVERIFY(m_window->view()->grabWindow().save(evidence));
}

QTEST_MAIN(tst_LibraryWindow)
#include "tst_LibraryWindow.moc"
