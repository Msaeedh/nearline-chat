#include <QColor>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtGui/qtestsupport_gui.h>

#define CHECK(condition) do { if (!(condition)) { qCritical("Task editor check failed at %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/PrivateTaskEditorFixture.qml")));
    CHECK(!engine.rootObjects().isEmpty());
    auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    CHECK(win && QTest::qWaitForWindowExposed(win));
    auto *editor = win->findChild<QObject *>(QStringLiteral("privateTaskEditor"));
    auto *title = win->findChild<QQuickItem *>(QStringLiteral("privateTaskTitleInput"));
    auto *year = win->findChild<QQuickItem *>(QStringLiteral("privateTaskReminderYear"));
    auto *save = win->findChild<QQuickItem *>(QStringLiteral("privateTaskSave"));
    CHECK(editor && editor->property("visible").toBool() && title && year && save);
    const auto item = [](QObject *parent, const char *role) { return parent->property(role).value<QQuickItem *>(); };
    auto *background = item(editor, "background");
    auto *yearText = item(year, "contentItem");
    CHECK(background && yearText);
    CHECK(background->property("color").value<QColor>() == win->property("sidebar").value<QColor>());
    CHECK(yearText->property("text").toString().size() == 4);
    CHECK(yearText->width() >= yearText->property("contentWidth").toDouble());
    CHECK(!save->isEnabled());
    CHECK(win->setProperty("darkMode", false));
    QCoreApplication::processEvents();
    CHECK(background->property("color").value<QColor>() == win->property("sidebar").value<QColor>());
    CHECK(title->property("color").value<QColor>() == win->property("ink").value<QColor>());
    CHECK(title->setProperty("text", QStringLiteral("Use the themed editor")) && save->isEnabled());
    CHECK(QMetaObject::invokeMethod(save, "clicked"));
    CHECK(win->property("savedTitle").toString() == QStringLiteral("Use the themed editor"));
}
