#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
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
    window->setProperty("stage", "idle");
    wait(80);
    auto *page = window->findChild<QQuickItem *>(QStringLiteral("deviceConnectionsPanel"));
    auto *back = window->findChild<QQuickItem *>(QStringLiteral("deviceConnectionsBack"));
    auto *clipboard = window->findChild<QQuickItem *>(QStringLiteral("linkedClipboardToggle"));
    CHECK(page && page->isVisible() && page->width() == window->width() && page->height() == window->height()
          && back && clipboard && !clipboard->isVisible());
    const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
        if (parent->isVisible() && parent->objectName() == name) return parent;
        for (auto *child : parent->childItems()) if (auto *item = self(self, child, name)) return item;
        return nullptr;
    };
    const auto item = [&](const char *name) { return findVisual(findVisual, window->contentItem(), QString::fromLatin1(name)); };
    const auto tap = [&](QQuickItem *control) {
        if (!control || !control->isVisible() || !control->isEnabled()) return false;
        click(control->mapToScene({control->width() / 2, control->height() / 2}).toPoint());
        wait(30);
        return true;
    };
    auto *pcTab = item("linkedDeviceTab_fixture-pc");
    auto *phoneTab = item("linkedDeviceTab_fixture-phone");
    CHECK(item("deviceConnectionsTabs") && pcTab && phoneTab);
    CHECK(tap(phoneTab) && page->property("selectedId").toString() == "fixture-phone");
    CHECK(item("deviceDisconnectedBanner"));
    CHECK(tap(item("connectionHealthToggle")) && page->property("healthExpanded").toBool());
    QVariant report;
    CHECK(QMetaObject::invokeMethod(page, "healthReport", Q_RETURN_ARG(QVariant, report)));
    CHECK(report.toString().contains("Route: unavailable") && !report.toString().contains("Studio")
          && !report.toString().contains("fixture-phone"));
    CHECK(tap(item("connectionHealthToggle")) && !page->property("healthExpanded").toBool());
    CHECK(tap(pcTab) && page->property("selectedId").toString() == "fixture-pc");
    window->resize(320, 570);
    wait(80);
    auto *viewTool = item("deviceTool_view");
    CHECK(viewTool && viewTool->width() <= window->width() && tap(viewTool));
    CHECK(page->property("toolId").toString() == "view" && !clipboard->isVisible());
    CHECK(window->property("actions").toInt() == 1
          && window->property("target").toString() == "fixture-pc" && window->property("stage").toString() == "connecting");
    CHECK(tap(back) && item("deviceToolsGrid") && window->property("stage").toString() == "connecting");
    CHECK(tap(item("resumeBackgroundDeviceTool")) && item("stopDeviceSession"));
    auto *stop = item("stopDeviceSession");
    CHECK(tap(stop) && window->property("stage").toString() == "idle");
    CHECK(page->property("toolId").toString().isEmpty() && page->isVisible());
    auto *shutdown = window->findChild<QObject *>(QStringLiteral("shutdownConfirmation"));
    CHECK(shutdown && window->property("shutdownRequests").toInt() == 0);
    // The launcher is Android-only. Trigger the same dialog on the desktop
    // fixture and use actual touch events to test Cancel and confirmation.
    const auto openShutdown = [&]() {
        return QMetaObject::invokeMethod(shutdown, "confirmDevice", Q_ARG(QVariant, QVariant("fixture-pc")),
                                         Q_ARG(QVariant, QVariant("Studio PC")));
    };
    CHECK(openShutdown());
    wait(250);
    CHECK(window->property("shutdownRequests").toInt() == 0 && tap(item("cancelShutdown")));
    wait(200);
    CHECK(window->property("shutdownRequests").toInt() == 0 && openShutdown());
    wait(250);
    CHECK(tap(item("submitShutdown")) && window->property("shutdownRequests").toInt() == 1
          && window->property("target").toString() == "fixture-pc");
    wait(200);
    window->setProperty("deviceRows", QVariantList{QVariantMap{{"device_id", "fixture-phone"},
        {"device_name", "Studio phone"}, {"device_type", "phone"}, {"localSessionAvailable", false}}});
    wait(60);
    CHECK(page->property("selectedId").toString() == "fixture-phone");
    CHECK(item("deviceDisconnectedBanner") && item("deviceTool_presenter"));
    auto *controlTool = item("deviceTool_control");
    CHECK(controlTool && !controlTool->isEnabled());
    CHECK(tap(back) && !page->isVisible());
    CHECK(QMetaObject::invokeMethod(window, "openMyDevices"));
    wait(220);
    // A disconnected pair has no live tool entry but both local-history routes remain.
    CHECK(!item("pairedDeviceTools_fixture-phone") && item("offlinePairedDevice_fixture-phone"));
    CHECK(!item("forgetUnpairedDevice_fixture-phone") && tap(item("openSavedDeviceChat_fixture-phone")));
    CHECK(window->property("savedConversation").toString() == "fixture-phone"
          && !window->property("savedFilesRequested").toBool());
    CHECK(QMetaObject::invokeMethod(window, "openMyDevices"));
    wait(220);
    CHECK(tap(item("openSavedDeviceFiles_fixture-phone")) && window->property("savedFilesRequested").toBool());
    CHECK(QMetaObject::invokeMethod(window, "openMyDevices"));
    wait(220);
    window->setProperty("deviceRows", QVariantList{QVariantMap{{"device_id", "fixture-phone"},
        {"device_name", "Studio phone"}, {"device_type", "phone"}, {"localSessionAvailable", true}}});
    wait(80);
    auto *pairedTool = item("pairedDeviceTools_fixture-phone");
    auto *unpairButton = item("unpairPairedDevice_fixture-phone");
    CHECK(pairedTool && unpairButton && !item("offlinePairedDevice_fixture-phone"));
    const auto nameCenter = pairedTool->mapToScene({pairedTool->width() / 2, pairedTool->height() / 2});
    const auto unpairCenter = unpairButton->mapToScene({unpairButton->width() / 2, unpairButton->height() / 2});
    CHECK(std::abs(nameCenter.y() - unpairCenter.y()) <= 1 && nameCenter.x() < unpairCenter.x());
    CHECK(tap(pairedTool));
    wait(220);
    CHECK(page->isVisible() && page->property("selectedId").toString() == "fixture-phone");
    if (page->property("editingAccess").toBool()) CHECK(tap(item("deviceSettingsBack")) && page->isVisible());
    CHECK(!item("deviceDisconnectedBanner") && item("deviceTool_control")->isEnabled());
    CHECK(tap(back) && !page->isVisible());
    window->setProperty("deviceRows", QVariantList{QVariantMap{{"device_id", "fixture-phone"},
        {"device_name", "Studio phone"}, {"device_type", "phone"}, {"localSessionAvailable", false}}});
    wait(60);
    CHECK(QMetaObject::invokeMethod(window, "openFromSettings") && page->isVisible());
    CHECK(item("deviceDisconnectedBanner") && !item("deviceTool_control")->isEnabled());
    window->resize(900, 850);
    wait(120);
    const auto *screenTool = item("deviceTool_view");
    const auto *storageTool = item("deviceTool_storage");
    const auto *presentationTool = item("deviceTool_presenter");
    CHECK(screenTool && storageTool && presentationTool
          && std::abs(screenTool->height() - storageTool->height()) <= 1
          && std::abs(screenTool->height() - presentationTool->height()) <= 1
          && std::abs(screenTool->width() - presentationTool->width()) <= 1);
    CHECK(!item("presentationHostPage") && tap(item("deviceTool_presenter")));
    CHECK(item("presentationHostPage") && !item("deviceToolsGrid"));
    CHECK(tap(back) && item("deviceToolsGrid") && !item("presentationHostPage"));
    window->setProperty("deviceRows", QVariantList{QVariantMap{{"device_id", "fixture-phone"},
        {"device_name", "Studio phone"}, {"device_type", "phone"}, {"localSessionAvailable", true}}});
    wait(60);
    CHECK(!item("deviceDisconnectedBanner") && item("deviceTool_control")->isEnabled());
    // Exercise Windows permission persistence even when this test runs on Linux.
    CHECK(page->setProperty("platformName", "windows"));
    CHECK(QMetaObject::invokeMethod(page, "setupAccess"));
    wait(40);
    CHECK(page->property("editingAccess").toBool() && window->property("savedAccess").toInt() == -1);
    CHECK(item("linkedClipboardToggle"));
    window->resize(720, 940);
    wait(80);
    CHECK(tap(item("saveTrustedDeviceAccess")) && window->property("savedAccess").toInt() == 639
          && window->property("savedPlaybackRoute").toString() == "fixture-vac-render"
          && !page->property("editingAccess").toBool());
    CHECK(QMetaObject::invokeMethod(page, "setupAccess"));
    CHECK(page->setProperty("accessDraft", 639 | 2048));
    wait(80);
    auto *micRoute = item("systemMicRoutePicker");
    CHECK(micRoute && micRoute->property("currentValue").toString() == "fixture-vb-render"
          && item("recheckSystemMicRoutes"));
    auto *saveAccess = item("saveTrustedDeviceAccess");
    CHECK(saveAccess && QMetaObject::invokeMethod(saveAccess, "clicked"));
    CHECK(window->property("savedMicRoute") == "fixture-vb-render"
          && window->property("savedAccess").toInt() == (639 | 2048)
          && !page->property("editingAccess").toBool());
    CHECK(QMetaObject::invokeMethod(page, "setupAccess"));
    window->setProperty("micRouteAvailable", false);
    wait(80);
    CHECK(!item("systemMicRoutePicker"));
    auto *saveWithoutMicRoute = item("saveTrustedDeviceAccess");
    CHECK(saveWithoutMicRoute && QMetaObject::invokeMethod(saveWithoutMicRoute, "clicked"));
    CHECK(page->property("editingAccess").toBool()
          && page->property("accessError").toString().contains("cannot verify CABLE Input"));
    window->setProperty("micRouteAvailable", true);
    wait(80);
    CHECK(item("systemMicRoutePicker")
          && QMetaObject::invokeMethod(item("saveTrustedDeviceAccess"), "clicked")
          && !page->property("editingAccess").toBool());
    window->resize(1000, 850);
    wait(80);
    window->setProperty("clipboardEnabled", true);
    wait(60);
    auto *scheduleAction = item("deviceToolsSchedulesButton");
    auto *clipboardAction = item("openLinkedClipboard");
    CHECK(scheduleAction && clipboardAction && scheduleAction->width() < page->width() / 2
          && clipboardAction->width() < page->width() / 2);
    CHECK(tap(item("editTrustedDeviceAccess")) && item("deviceSettingsPage") && !item("deviceToolsGrid"));
    auto *micToggle = item("deviceAccess_2048");
    auto *presentationToggle = item("deviceAccess_8192");
    auto *micPicker = item("systemMicRoutePicker");
    CHECK(micToggle && presentationToggle && micPicker);
    const auto indicator = [](QQuickItem *control) {
        return qobject_cast<QQuickItem *>(control->property("indicator").value<QObject *>());
    };
    CHECK(indicator(micToggle) && indicator(clipboard) && indicator(micToggle)->width() == indicator(clipboard)->width());
    CHECK(micToggle->mapToScene({0, 0}).y() < micPicker->mapToScene({0, 0}).y()
          && micPicker->mapToScene({0, 0}).y() < presentationToggle->mapToScene({0, 0}).y());
    const auto capture = qEnvironmentVariable("NEARLINE_SETTINGS_TEST_SCREENSHOT");
    if (!capture.isEmpty()) CHECK(window->grabWindow().save(capture));
    CHECK(tap(item("deviceSettingsBack")) && item("deviceToolsGrid")
          && page->property("selectedId").toString() == "fixture-phone");
    CHECK(tap(item("deviceTool_audio")) && page->property("toolId").toString().isEmpty());
    CHECK(window->property("playbackStage").toString() == "audioListening");
    CHECK(item("deviceToolsGrid") && item("deviceTool_control")->isEnabled());
    CHECK(tap(item("editTrustedDeviceAccess")) && item("deviceSettingsPage"));
    CHECK(tap(item("deviceSettingsBack")) && item("deviceToolsGrid")
          && window->property("playbackStage").toString() == "audioListening");
    window->setProperty("microphoneStage", "systemMicReceiving");
    wait(60);
    CHECK(tap(item("deviceTool_view")) && window->property("stage").toString() == "connecting");
    CHECK(tap(item("stopDeviceSession")) && window->property("playbackStage") == "audioListening");
    CHECK(tap(item("stopMedia_playback")) && window->property("microphoneStage") == "systemMicReceiving");
    CHECK(tap(back) && !page->isVisible() && window->property("microphoneStage") == "systemMicReceiving");
    window->setProperty("microphoneStage", "idle");
    window->setProperty("deviceRows", QVariantList{QVariantMap{{"device_id", "fixture-pc"},
        {"device_name", "Studio PC"}, {"device_type", "pc"}, {"localSessionAvailable", true}}});
    page->setProperty("platformName", "android");
    CHECK(QMetaObject::invokeMethod(window, "openFromSettings") && page->isVisible());
    wait(120);
    CHECK(!item("deviceTool_audio"));
    CHECK(tap(item("deviceTool_phonePcAudio")) && item("phoneAsPcSpeakerMic"));
    CHECK(tap(item("enablePhoneSpeakerAndMic")));
    CHECK(window->property("playbackStage") == "audioListening"
          && window->property("microphoneStage") == "systemMicSending");
    CHECK(tap(item("phonePcSpeakerSwitch")));
    CHECK(window->property("playbackStage") == "idle"
          && window->property("microphoneStage") == "systemMicSending");
    CHECK(tap(item("phonePcSpeakerSwitch")) && tap(item("stopPhoneSpeakerAndMic")));
    CHECK(window->property("playbackStage") == "idle" && window->property("microphoneStage") == "idle");
    const auto denied = QStringLiteral("Saved permissions do not allow this phone microphone. [NL-1342]");
    const auto postToast = [window](const char *id, const QString &body) {
        window->setProperty("toastEntries", QVariantList{QVariantMap{{"id", id}, {"kind", "connection"},
            {"title", "Device Tools"}, {"body", body}}});
    };
    CHECK(item("phoneMicrophoneStatus"));
    postToast("before-banner", denied);
    CHECK(item("importantNoticeToast"));
    window->setProperty("microphoneMessage", denied);
    CHECK(item("deviceErrorBanner") && !item("phoneMicrophoneStatus") && !item("importantNoticeToast"));
    postToast("during-banner", denied);
    CHECK(!item("importantNoticeToast"));
    postToast("separate-message", QStringLiteral("A different notice"));
    CHECK(item("importantNoticeToast"));
    CHECK(tap(item("dismissDeviceError")) && !item("deviceErrorBanner") && !item("phoneMicrophoneStatus"));

    // A changed error is shown once, then clears on its own rather than
    // reappearing as the lower status text when the banner expires.
    window->setProperty("microphoneMessage", QStringLiteral("No compatible route. [NL-1370]"));
    CHECK(item("deviceErrorBanner") && !item("phoneMicrophoneStatus"));
    for (int i = 0; i < 230 && item("deviceErrorBanner"); ++i) wait(50);
    CHECK(!item("deviceErrorBanner"));
    CHECK(!item("phoneMicrophoneStatus") && !item("importantNoticeToast"));
    window->setProperty("microphoneMessage", QStringLiteral("Phone microphone off."));
    CHECK(item("phoneMicrophoneStatus"));
    CHECK(tap(back) && QMetaObject::invokeMethod(window, "openMyDevices"));
    window->setProperty("deviceRows", QVariantList{QVariantMap{{"device_id", "fixture-phone"},
        {"device_name", "Studio phone"}, {"device_type", "phone"}, {"localSessionAvailable", false}}});
    wait(250);
    CHECK(tap(item("unpairOfflineDevice_fixture-phone")));
    wait(250);
    CHECK(tap(item("confirmUnpairDevice")));
    wait(250);
    CHECK(!item("offlinePairedDevice_fixture-phone") && item("unpairedDevice_fixture-phone")
          && item("openSavedDeviceChat_fixture-phone"));
    CHECK(tap(item("forgetUnpairedDevice_fixture-phone")));
    wait(250);
    CHECK(tap(item("confirmForgetUnpairedDevice")));
    wait(250);
    CHECK(!item("unpairedDevice_fixture-phone"));
    return 0;
}
