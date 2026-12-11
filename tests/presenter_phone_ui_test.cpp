#include <QEventLoop>
#include <QGuiApplication>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QtGui/qtestsupport_gui.h>

#define CHECK(condition) do { if (!(condition)) { qCritical("Presenter phone UI check failed at %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/PresenterPhoneFixture.qml")));
    CHECK(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    CHECK(window && QTest::qWaitForWindowExposed(window));
    const auto wait = [] {
        QEventLoop loop;
        QTimer::singleShot(45, &loop, &QEventLoop::quit);
        loop.exec();
    };
    const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
        if (parent->objectName() == name && parent->isVisible()) return parent;
        for (auto *child : parent->childItems())
            if (auto *match = self(self, child, name)) return match;
        return nullptr;
    };
    const auto tap = [&](const char *name) {
        auto *control = findVisual(findVisual, window->contentItem(), QString::fromLatin1(name));
        if (!control || !control->isVisible() || !control->isEnabled()) return false;
        const auto at = control->mapToScene({control->width() / 2, control->height() / 2}).toPoint();
        if (!QRect({0, 0}, window->size()).contains(at)) return false;
        const auto *device = QTest::createTouchDevice();
        using Point = QEventPoint;
        for (auto state : {Point::Pressed, Point::Released}) {
            qt_handleTouchEvent(window, device, {Point(0, state, at, window->mapToGlobal(at))});
            QCoreApplication::processEvents();
        }
        wait();
        return true;
    };
    const auto mode = [window, wait](int value) { window->setProperty("mode", value); wait(); };
    const auto last = [window](const char *text, int value) {
        return window->property("lastOperation").toString() == QLatin1String(text)
            && (value < 0 || window->property("argument").toInt() == value);
    };
    CHECK(!tap("presenterPhonePlayback"));
    mode(1);
    CHECK(tap("presenterPhoneNext") && last("preview", 3));
    CHECK(tap("presenterPhonePlayback") && last("start", -1));
    mode(2);
    CHECK(tap("presenterPhonePrevious") && last("jump", 1));
    CHECK(tap("presenterPhonePlayback") && last("pause", -1));
    auto *picker = window->findChild<QQuickItem *>(QStringLiteral("presenterPhonePage"));
    CHECK(picker && picker->setProperty("value", 8));
    CHECK(tap("presenterPhoneJump") && last("jump", 7));
    mode(3);
    CHECK(tap("presenterPhonePlayback") && last("resume", -1));
    CHECK(tap("presenterPhoneEnd") && last("end", -1));
    mode(4);
    CHECK(!tap("presenterPhonePlayback"));
    CHECK(tap("presenterCancelPdf") && last("cancel-upload", -1));
    auto *upload = window->findChild<QQuickItem *>(QStringLiteral("presenterUploadPdf"));
    CHECK(upload && upload->isVisible() && upload->isEnabled());
    CHECK(tap("presenterGalleryToggle") && last("thumbnails", 0));
    CHECK(!tap("presenterPhonePlayback"));
    CHECK(tap("presenterGalleryAfter") && last("thumbnails", 9));
    CHECK(tap("presenterThumbnail_9") && last("preview", 9));
    CHECK(tap("presenterPhonePlayback") && last("start", -1));
}
