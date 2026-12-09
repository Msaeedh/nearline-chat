#include <QEventLoop>
#include <QGuiApplication>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QtGui/qtestsupport_gui.h>

#define CHECK(condition) do { if (!(condition)) { qCritical("Android control UI test failed at line %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/AndroidControlFixture.qml")));
    CHECK(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    CHECK(window && QTest::qWaitForWindowExposed(window));
    const auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    auto *image = window->findChild<QQuickItem *>(QStringLiteral("linkedRemoteImage"));
    auto *recents = window->findChild<QQuickItem *>(QStringLiteral("linkedPhoneRecents"));
    CHECK(image && recents);
    for (int i = 0; i < 50 && image->property("paintedWidth").toDouble() <= 0; ++i) wait(20);
    const auto imageWidth = image->property("paintedWidth").toDouble();
    const auto imageHeight = image->property("paintedHeight").toDouble();
    CHECK(imageWidth > 80 && imageHeight > 80 && recents->isVisible());
    const auto *device = QTest::createTouchDevice();
    using Point = QEventPoint;
    const auto touch = [&](Point::State state, QPoint position) {
        qt_handleTouchEvent(window, device, {Point(0, state, position, window->mapToGlobal(position))});
        QCoreApplication::processEvents();
    };
    const auto click = [&](QPoint target) {
        touch(Point::Pressed, target);
        touch(Point::Released, target);
    };
    const auto point = [image](double y) {
        return image->mapToScene({image->width() * 0.5, image->height() * y}).toPoint();
    };
    click(point(0.5));
    CHECK(window->property("tapCount").toInt() == 1);
    touch(Point::Pressed, point(0.65));
    touch(Point::Updated, point(0.60));
    touch(Point::Updated, point(0.50));
    touch(Point::Updated, point(0.37));
    touch(Point::Released, point(0.37));
    CHECK(window->property("swipeCount").toInt() == 1 && window->property("tapCount").toInt() == 1);
    click(recents->mapToScene({recents->width() * 0.5, recents->height() * 0.5}).toPoint());
    CHECK(window->property("navigation").toInt() == 2);
    window->setProperty("enabledInput", false);
    wait(20);
    click(point(0.5));
    CHECK(!recents->isVisible() && window->property("tapCount").toInt() == 1);
    return 0;
}
