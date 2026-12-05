#include <functional>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QThread>
#include <QtGui/qtestsupport_gui.h>
#include <QVariantList>
#include <QVariantMap>

namespace {
bool await(const std::function<bool()> &condition) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 1500) {
        QCoreApplication::processEvents();
        if (condition()) return true;
        QThread::msleep(8);
    }
    return condition();
}
QQuickItem *findVisible(QQuickItem *parent, const QString &name) {
    if (parent->isVisible() && parent->objectName() == name) return parent;
    for (auto *child : parent->childItems())
        if (auto *match = findVisible(child, name)) return match;
    return nullptr;
}
void mouseClick(QQuickWindow *window, const QPointF &pos) {
    const auto global = window->mapToGlobal(pos.toPoint());
    QMouseEvent down(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &down);
    QMouseEvent up(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &up);
}
class TouchSequence : public QTest::QTouchEventSequence {
public:
    TouchSequence(QWindow *window, QPointingDevice *device) : QTouchEventSequence(window, device, false) {}
};
void touchTap(QQuickWindow *window, const QPointF &pos, QPointingDevice *device) {
    TouchSequence tap(window, device);
    tap.press(0, pos.toPoint(), window).commit();
    tap.release(0, pos.toPoint(), window).commit();
}
}

#define CHECK(condition) do { if (!(condition)) { qCritical("Reaction picker failed at line %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/ReactionPickerFixture.qml")));
    CHECK(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    CHECK(window && window->contentItem());
    auto *picker = window->findChild<QObject *>(QStringLiteral("messageReactionPicker"));
    CHECK(picker);
    auto control = [&](const char *name) { return findVisible(window->contentItem(), QString::fromLatin1(name)); };
    auto center = [](QQuickItem *item) { return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)); };
    auto opened = [&] { return picker->property("opened").toBool(); };
    auto count = [&] { return window->property("attempts").toInt(); };
    auto click = [&](const char *name) {
        auto *item = control(name);
        if (!item || !item->isEnabled()) return false;
        mouseClick(window, center(item));
        return true;
    };
    CHECK(await([&] { const auto *button = control("reactToMessage_a"); return window->isExposed() && button && button->height() >= 44 && button->width() >= 48; }));
    CHECK(click("reactToMessage_a") && await(opened));
    const auto generation = window->property("delegateGeneration").toInt();
    window->setProperty("rows", QVariantList{QVariantMap{{"messageId", "a"}, {"outgoing", false}, {"text", "Hello"}},
                                            QVariantMap{{"messageId", "b"}, {"text", "Second message"}}});
    CHECK(await([&] { return window->property("delegateGeneration").toInt() > generation && control("reactionChoice_0"); }));
    CHECK(opened() && picker->property("targetId").toString() == "a");
    window->setProperty("reason", "Reconnect to the room to react.");
    CHECK(await([&] { return !control("reactionChoice_0")->isEnabled(); }) && opened() && count() == 0);
    window->setProperty("reason", "");
    window->setProperty("acceptsReaction", false);
    CHECK(await([&] { return control("reactionChoice_0")->isEnabled(); }) && click("reactionChoice_0"));
    CHECK(opened() && count() == 1 && !picker->property("error").toString().isEmpty());
    window->setProperty("acceptsReaction", true);
    CHECK(click("reactionChoice_0") && await([&] { return !opened(); }));
    CHECK(count() == 2 && window->property("submittedId").toString() == "a"
          && window->property("submittedEmoji").toString() == QString::fromUtf8("👍"));

    // Use real touch events for the next picker entry and confirmation.
    auto *touchscreen = QTest::createTouchDevice();
    window->setProperty("conversation", "room:two");
    window->setProperty("rows", QVariantList{QVariantMap{{"messageId", "b"}, {"text", "Room message"},
                                                        {"myReaction", QString::fromUtf8("👍")}}});
    CHECK(await([&] { return control("reactToMessage_b"); }));
    touchTap(window, center(control("reactToMessage_b")), touchscreen);
    CHECK(await(opened) && picker->property("targetId").toString() == "b");
    touchTap(window, center(control("reactionChoice_0")), touchscreen);
    CHECK(await([&] { return !opened(); }) && count() == 3
          && window->property("submittedId").toString() == "b"
          && window->property("submittedEmoji").toString().isEmpty());

    CHECK(click("reactToMessage_b") && await(opened));
    window->setProperty("conversation", "room:another");
    CHECK(await([&] { return !opened(); }) && count() == 3);
    return 0;
}
