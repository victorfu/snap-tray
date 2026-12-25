#include "ReviewImage.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickView>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("SnapTrayScrollReview");
    QCommandLineParser parser;
    parser.setApplicationDescription("Offline scrolling capture review. No desktop capture or export.");
    parser.addHelpOption();
    parser.addPositionalArgument("png", "Independently verified review fixture", "[png]");
    parser.process(app);
    const auto args = parser.positionalArguments();
    if (args.size() > 1) parser.showHelp(2);

    QQuickStyle::setStyle("Basic");
    SnapTray::registerReviewTypes();
    SnapTray::ReviewModel model;
    const auto sample = QDir(QCoreApplication::applicationDirPath())
        .absoluteFilePath("../mac265/phase15/checked/w3.png");
    if (!args.isEmpty()) model.load(args.first());
    else if (QFileInfo::exists(sample)) model.load(sample);

    QQuickView view;
    view.engine()->addImportPath(QStringLiteral("qrc:/"));
    view.setInitialProperties({{"review", QVariant::fromValue(&model)}});
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setMinimumSize({700, 520});
    view.setTitle(QStringLiteral("SnapTray · 長截圖 · 離線評審"));
    view.setSource(QUrl(QStringLiteral("qrc:/review/ScrollReview.qml")));
    if (view.status() != QQuickView::Ready) return 1;
    view.show();
    return app.exec();
}
