#include <QEventLoop>
#include <QGuiApplication>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>
#include <QtGui/qtestsupport_gui.h>

#define CHECK(condition) do { if (!(condition)) { qCritical("Touchpad test failed at line %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/PhoneTouchpadFixture.qml")));
    CHECK(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    CHECK(window && window->isVisible());
    const auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    CHECK(QTest::qWaitForWindowExposed(window));
    const auto *device = QTest::createTouchDevice();
    using Point = QEventPoint;
    const auto point = [window](int id, Point::State state, QPoint position) {
        return Point(id, state, position, window->mapToGlobal(position));
    };
    const auto touch = [&](QList<Point> points) {
        qt_handleTouchEvent(window, device, points);
        QCoreApplication::processEvents();
    };
    const QPoint start(80, 90), other(170, 90);
    const auto count = [&](const char *name) { return window->property(name).toInt(); };

    touch({point(0, Point::Pressed, start)});
    touch({point(0, Point::Released, start)});
    CHECK(count("leftClicks") == 1 && count("rightClicks") == 0);

    touch({point(0, Point::Pressed, start)});
    wait(620);
    touch({point(0, Point::Released, start)});
    CHECK(count("rightClicks") == 1 && count("leftClicks") == 1);

    touch({point(0, Point::Pressed, start)});
    touch({point(0, Point::Updated, start + QPoint(40, 0))});
    touch({point(0, Point::Released, start + QPoint(40, 0))});
    CHECK(count("movement") > 0 && count("leftClicks") == 1);
    const auto moved = count("movement");

    const QPoint delta(0, 60), remaining(0, 90);
    touch({point(0, Point::Pressed, start), point(1, Point::Pressed, other)});
    touch({point(0, Point::Updated, start + delta), point(1, Point::Updated, other + delta)});
    touch({point(0, Point::Stationary, start + delta), point(1, Point::Released, other + delta)});
    touch({point(0, Point::Updated, start + remaining)});
    touch({point(0, Point::Released, start + remaining)});
    CHECK(count("scroll") != 0 && count("movement") == moved && count("leftClicks") == 1 && count("rightClicks") == 1);
    // A double tap where the second contact moves should hold the
    // left button before transmitting movement, then always release it.
    touch({point(0, Point::Pressed, start)});
    touch({point(0, Point::Released, start)});
    window->setProperty("inputLog", QString());
    touch({point(0, Point::Pressed, start)});
    touch({point(0, Point::Updated, start + QPoint(40, 0))});
    touch({point(0, Point::Released, start + QPoint(40, 0))});
    CHECK(count("buttonsDown") == 1 && count("buttonsUp") == 1);
    CHECK(window->property("inputLog").toString() == "DMU");

    const auto swipe = [&](int fingers, QPoint shift) {
        QList<Point> press, move, lift;
        for (int i = 0; i < fingers; ++i) {
            const QPoint position(40 + i * 55, 75);
            press.append(point(i, Point::Pressed, position));
            move.append(point(i, Point::Updated, position + shift));
            lift.append(point(i, Point::Released, position + shift));
        }
        touch(press);
        touch(move);
        touch(lift);
    };
    swipe(3, QPoint(0, 60));
    CHECK(count("gesture") == 0);
    swipe(3, QPoint(0, -55));
    CHECK(count("gesture") == 1);
    swipe(4, QPoint(60, 0));
    CHECK(count("gesture") == 3);
    return 0;
}
