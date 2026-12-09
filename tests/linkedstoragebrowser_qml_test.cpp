#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>

#define REQUIRE(x) do { if (!(x)) { qCritical("Folder browser line %d: %s", __LINE__, #x); return 1; } } while(false)

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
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
