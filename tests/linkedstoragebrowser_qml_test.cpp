#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSettings>
#include <QQuickItem>
#include <QDragEnterEvent>
#include <QMimeData>

#define REQUIRE(x) do { if (!(x)) { qCritical("Folder browser line %d: %s", __LINE__, #x); return 1; } } while(false)

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("NearlineStorageFixture"));
    QCoreApplication::setApplicationName(QStringLiteral("ViewModes"));
    QSettings prefs;
    prefs.setValue(QStringLiteral("linkedStorageBrowser/mode"), 1);
    prefs.sync();
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/LinkedStorageBrowserFixture.qml")));
    REQUIRE(!engine.rootObjects().isEmpty());
    auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    REQUIRE(win);
    QCoreApplication::processEvents();
    auto *files = win->findChild<QObject *>("linkedStorageList");
    auto *compared = win->findChild<QObject *>("linkedFolderComparisonList");
    auto *compareButton = win->findChild<QObject *>("compareLinkedFolderButton");
    auto *uploadButton = win->findChild<QObject *>("linkedStorageUpload");
    auto *mkdirButton = win->findChild<QObject *>("linkedStorageNewFolder");
    REQUIRE(files && compared && compareButton && uploadButton && mkdirButton);
    REQUIRE(win->setProperty("volumeList", true));
    REQUIRE(!uploadButton->property("enabled").toBool() && !mkdirButton->property("enabled").toBool()
            && !compareButton->property("enabled").toBool());
    REQUIRE(win->setProperty("volumeList", false));
    REQUIRE(uploadButton->property("enabled").toBool() && mkdirButton->property("enabled").toBool());
    REQUIRE(files->property("count").toInt() == 1 && compared->property("count").toInt() == 0);
    REQUIRE(compareButton->property("enabled").toBool());
    auto *search = win->findChild<QObject *>("linkedStorageSearch");
    auto *sort = win->findChild<QObject *>("linkedStorageSort");
    auto *type = win->findChild<QObject *>("linkedStorageTypeFilter");
    auto *toolbarViewPicker = win->findChild<QQuickItem *>("linkedStorageViewMode");
    auto *storageBrowser = win->findChild<QObject *>("linkedStorageBrowser");
    REQUIRE(search && sort && type && toolbarViewPicker && storageBrowser);
    REQUIRE(search->parent() == type->parent() && sort->parent() == toolbarViewPicker->parent()
            && search->parent() == sort->parent());
    QVariant handled;
    REQUIRE(QMetaObject::invokeMethod(storageBrowser, "backWithinStorage", Q_RETURN_ARG(QVariant, handled)));
    REQUIRE(handled.toBool() && win->property("storageBackCount").toInt() == 1);
    REQUIRE(win->setProperty("canBrowseBack", false));
    REQUIRE(QMetaObject::invokeMethod(storageBrowser, "backWithinStorage", Q_RETURN_ARG(QVariant, handled)));
    REQUIRE(!handled.toBool() && win->property("storageBackCount").toInt() == 1);
    REQUIRE(win->setProperty("canBrowseBack", true));
    REQUIRE(QMetaObject::invokeMethod(win, "addSampleRows"));
    const auto namesAre = [&](const char *expect) {
        QVariant names;
        return QMetaObject::invokeMethod(win, "visibleNames", Q_RETURN_ARG(QVariant, names))
            && names.toString() == QString::fromLatin1(expect);
    };
    REQUIRE(sort->setProperty("currentIndex", 2) && namesAre("Work,Photo.png,other.png,memo.txt"));
    REQUIRE(sort->setProperty("currentIndex", 3) && namesAre("Work,memo.txt,other.png,Photo.png"));
    REQUIRE(type->setProperty("currentIndex", 1) && namesAre("Work,other.png,Photo.png"));
    REQUIRE(search->setProperty("text", QStringLiteral("PHOTO")) && namesAre("Photo.png"));
    REQUIRE(search->setProperty("text", QStringLiteral("missing")) && namesAre(""));
    REQUIRE(search->setProperty("text", QString{}));

    REQUIRE(QMetaObject::invokeMethod(win, "showRename"));
    auto *rename = win->findChild<QObject *>("linkedStorageConfirmRename");
    auto *newName = win->findChild<QObject *>("linkedStorageNewName");
    REQUIRE(rename && newName && !rename->property("enabled").toBool());
    REQUIRE(newName->setProperty("text", QStringLiteral("../escape.png")));
    REQUIRE(!rename->property("enabled").toBool());
    REQUIRE(newName->setProperty("text", QStringLiteral("Trip.png")) && rename->property("enabled").toBool());
    REQUIRE(QMetaObject::invokeMethod(rename, "clicked"));
    REQUIRE(win->property("renamed").toString() == QStringLiteral("Photo.png → Trip.png"));

    QVariant prepared;
    REQUIRE(QMetaObject::invokeMethod(win, "prepareTestDrag", Q_RETURN_ARG(QVariant, prepared)));
    auto *dragHandle = win->findChild<QObject *>("linkedStorageDragHandle");
    auto *discardDrag = win->findChild<QObject *>("linkedStorageDiscardDrag");
    REQUIRE(prepared.toBool() && dragHandle && discardDrag);
    REQUIRE(dragHandle->property("visible").toBool()
            && dragHandle->property("text").toString().contains(QStringLiteral("Photo.png")));
    REQUIRE(QMetaObject::invokeMethod(discardDrag, "clicked"));
    REQUIRE(!dragHandle->property("visible").toBool());

    auto *viewMode = win->findChild<QObject *>("linkedStorageViewMode");
    auto *browser = win->findChild<QObject *>("linkedStorageBrowser");
    REQUIRE(viewMode && browser && browser->property("viewMode").toInt() == 1);
    for (const int mode : {0, 2, 3}) {
        REQUIRE(QMetaObject::invokeMethod(viewMode, "activated", Q_ARG(int, mode)));
        QCoreApplication::processEvents();
        REQUIRE(browser->property("viewMode").toInt() == mode);
        REQUIRE(browser->property("iconView").toBool() == (mode >= 2));
        REQUIRE(namesAre("Work,other.png,Photo.png"));
    }
    REQUIRE(win->setProperty("volumeList", true));
    REQUIRE(browser->property("viewMode").toInt() == 0);
    REQUIRE(win->setProperty("volumeList", false));
    REQUIRE(browser->property("viewMode").toInt() == 3);
    QVariant copied;
    REQUIRE(QMetaObject::invokeMethod(win, "exerciseDrops", Q_RETURN_ARG(QVariant, copied)));
    REQUIRE(copied.toBool());
    auto *target = win->findChild<QQuickItem *>("linkedStorageDropTarget");
    REQUIRE(target && target->isVisible() && target->isEnabled() && !target->boundingRect().isEmpty());
    const auto drop = [&](const QList<QUrl> &urls, Qt::DropActions actions) {
        const auto point = target->mapToScene(target->boundingRect().center());
        QMimeData mime;
        mime.setUrls(urls);
        QDragLeaveEvent leave;
        QCoreApplication::sendEvent(win, &leave);
        QDragEnterEvent enter(point.toPoint(), actions, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(win, &enter);
        if (!enter.isAccepted()) return false;
        QDropEvent event(point, actions, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(win, &event);
        return event.isAccepted() && event.dropAction() == Qt::CopyAction;
    };
    const auto local = QUrl::fromLocalFile(QStringLiteral("/a.txt"));
    REQUIRE(!drop({local}, Qt::MoveAction));
    const auto another = QUrl::fromLocalFile(QStringLiteral("/b.txt"));
    REQUIRE(!drop(QList<QUrl>(33, local), Qt::CopyAction));
    REQUIRE(drop({local, another}, Qt::CopyAction | Qt::MoveAction));
    REQUIRE(win->property("dropCount").toInt() == 3);
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/LinkedStorageBrowserFixture.qml")));
    REQUIRE(engine.rootObjects().size() == 2);
    auto *secondBrowser = engine.rootObjects().last()->findChild<QObject *>("linkedStorageBrowser");
    REQUIRE(secondBrowser && secondBrowser->property("viewMode").toInt() == 3);
    auto *progress = win->findChild<QObject *>("linkedStorageProgress");
    auto *retry = win->findChild<QObject *>("linkedStorageRetry");
    auto *cancel = win->findChild<QObject *>("linkedStorageCancelTransfer");
    auto *label = win->findChild<QObject *>("linkedStorageTransferLabel");
    REQUIRE(progress && retry && cancel && label);
    auto transfer = [&](int step) {
        return QMetaObject::invokeMethod(win, "transferAt", Q_ARG(QVariant, QVariant(step)));
    };
    REQUIRE(transfer(1) && progress->property("indeterminate").toBool());
    REQUIRE(label->property("text").toString().contains(QStringLiteral("this device")));
    REQUIRE(transfer(2) && progress->property("value").toDouble() == 0.5);
    auto *position = win->findChild<QObject *>("linkedStorageBatchPosition");
    REQUIRE(position && position->property("visible").toBool()
            && position->property("text").toString() == QStringLiteral("File 2 of 3"));
    REQUIRE(label->property("text").toString().contains(QStringLiteral("linked device")));
    REQUIRE(transfer(3) && progress->property("indeterminate").toBool());
    REQUIRE(QMetaObject::invokeMethod(cancel, "clicked") && win->property("stops").toInt() == 1);
    REQUIRE(transfer(4) && retry->property("visible").toBool() && !progress->property("visible").toBool());
    REQUIRE(QMetaObject::invokeMethod(retry, "clicked") && win->property("retries").toInt() == 1);
    REQUIRE(transfer(0));
    REQUIRE(win->setProperty("compareState", "working"));
    REQUIRE(!compareButton->property("enabled").toBool());
    REQUIRE(win->setProperty("compareState", "ready"));
    QCoreApplication::processEvents();
    REQUIRE(files->property("count").toInt() == 0 && compared->property("count").toInt() == 1);
    const auto clears = win->property("clearCount").toInt();
    REQUIRE(win->setProperty("sessionActive", false));
    QCoreApplication::processEvents();
    REQUIRE(win->property("clearCount").toInt() == clears + 1);
    REQUIRE(win->property("compareState").toString().isEmpty() && compared->property("count").toInt() == 0
            && files->property("count").toInt() == 0);
    return 0;
}
