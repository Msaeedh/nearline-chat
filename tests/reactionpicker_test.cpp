#include <functional>

#include <QCoreApplication>
#include <QColor>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <memory>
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
void settleLayout() {
    // Popup visibility can change synchronously; its anchored children are
    // laid out during polish on the next render pass.
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 45) {
        QCoreApplication::processEvents();
        QThread::msleep(3);
    }
}
QQuickItem *findVisible(QQuickItem *parent, const QString &name) {
    if (parent->isVisible() && parent->objectName() == name) return parent;
    for (auto *child : parent->childItems())
        if (auto *match = findVisible(child, name)) return match;
    return nullptr;
}
void mouseClick(QQuickWindow *window, const QPointF &pos, Qt::MouseButton button = Qt::LeftButton) {
    const auto global = window->mapToGlobal(pos.toPoint());
    QMouseEvent down(QEvent::MouseButtonPress, pos, global, button, button, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &down);
    QMouseEvent up(QEvent::MouseButtonRelease, pos, global, button, Qt::NoButton, Qt::NoModifier);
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
    std::unique_ptr<QObject> playback;
    QQmlApplicationEngine engine;
    QQmlComponent playbackComponent(&engine);
    playbackComponent.setData(R"(
        import QtQuick
        QtObject {
            property string playbackKey: ""
            property string playbackState: "idle"
            property real playbackPosition: 0
            property real playbackDuration: 12000
            property bool playbackSeekable: true
            function togglePlayback(note, key) {
                playbackKey = key
                playbackState = playbackState === "playing" ? "paused" : "playing"
            }
            function stopPlayback() {
                playbackState = "idle"
                playbackPosition = 0
            }
            function seekPlayback(position) { playbackPosition = position }
            function displaySize(row) { return "" }
            function discardIncomingShare(files) {}
        }
    )", QUrl());
    playback.reset(playbackComponent.create());
    CHECK(playback);
    engine.rootContext()->setContextProperty("attachments", playback.get());
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/ReactionPickerFixture.qml")));
    CHECK(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    CHECK(window && window->contentItem());
    auto *picker = window->findChild<QObject *>(QStringLiteral("messageReactionPicker"));
    auto *chooser = window->findChild<QObject *>(QStringLiteral("incomingShare"));
    CHECK(chooser);
    const auto chooserOpened = [&] { return chooser->property("opened").toBool(); };
    CHECK(picker);
    auto control = [&](const char *name) { return findVisible(window->contentItem(), QString::fromLatin1(name)); };
    auto center = [](QQuickItem *item) { return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)); };
    auto opened = [&] { return picker->property("opened").toBool(); };
    auto count = [&] { return window->property("attempts").toInt(); };
    auto click = [&](const char *name) {
        settleLayout();
        auto *item = control(name);
        if (!item || !item->isEnabled()) return false;
        mouseClick(window, center(item));
        return true;
    };
    auto openMenu = [&](const char *name) {
        auto *item = control(name);
        if (!item) return false;
        mouseClick(window, center(item), Qt::RightButton);
        return await(opened);
    };
    CHECK(await([&] { return window->isExposed() && control("messageMenuTarget_a"); }));
    CHECK(openMenu("messageMenuTarget_a"));
    CHECK(control("messageMenuCopy") && !control("messageMenuSave") && !control("messageMenuSeen")
          && !control("messageMenuOpenWith"));
    CHECK(click("messageMenuCopy") && await([&] { return !opened(); }));
    CHECK(window->property("copiedText").toString() == "Hello");

    CHECK(openMenu("messageMenuTarget_a"));
    const auto generation = window->property("delegateGeneration").toInt();
    window->setProperty("rows", QVariantList{QVariantMap{{"messageId", "a"}, {"outgoing", false}, {"text", "Hello"}},
                                            QVariantMap{{"messageId", "b"}, {"text", "Second message"}}});
    CHECK(await([&] { return window->property("delegateGeneration").toInt() > generation && control("messageMenuReact"); }));
    CHECK(opened() && picker->property("targetId").toString() == "a");
    CHECK(click("messageMenuReact") && await([&] { return control("reactionChoice_0"); }));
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

    // Both choices open the chooser with the same source; only the named
    // mode supplies the original display name.
    CHECK(openMenu("messageMenuTarget_a"));
    CHECK(click("messageMenuForward") && await([&] { return control("messageForwardWithSender"); }));
    CHECK(click("messageForwardWithSender"));
    CHECK(await([&] { return !opened() && window->property("forwardingRequests").toInt() == 1; }));
    CHECK(window->property("forwardedSource").toString() == "a"
          && window->property("forwardedSender").toString() == "Alice Example");
    CHECK(await(chooserOpened) && window->property("forwardingSubmissions").toInt() == 0);
    CHECK(chooser->setProperty("destination", 0));
    CHECK(await([&] { return control("shareConfirmDestination") && control("shareConfirmDestination")->isEnabled(); }));
    CHECK(click("shareConfirmDestination") && await([&] { return !chooserOpened(); }));
    CHECK(window->property("forwardingSubmissions").toInt() == 1
          && window->property("forwardedTarget").toString() == "synthetic-peer");
    CHECK(openMenu("messageMenuTarget_a"));
    CHECK(click("messageMenuForward") && await([&] { return control("messageForwardCopy"); }));
    CHECK(click("messageForwardCopy"));
    CHECK(await([&] { return !opened() && window->property("forwardingRequests").toInt() == 2; }));
    CHECK(window->property("forwardedSource").toString() == "a"
          && window->property("forwardedSender").toString().isEmpty());
    CHECK(await(chooserOpened) && window->property("forwardingSubmissions").toInt() == 1);
    CHECK(QMetaObject::invokeMethod(chooser, "close") && await([&] { return !chooserOpened(); }));

    // Long touch opens the menu. A swipe should move the list rather than menu.
    auto *touchscreen = QTest::createTouchDevice();
    window->setProperty("conversation", "room:two");
    QVariantList roomMessages{QVariantMap{{"messageId", "b"}, {"text", "Room message"},
        {"myReaction", QString::fromUtf8("👍")}}};
    for (int i = 0; i < 12; ++i)
        roomMessages.append(QVariantMap{{"messageId", QString::number(i)}, {"text", "Other message"}});
    window->setProperty("rows", roomMessages);
    CHECK(await([&] { return control("messageMenuTarget_b"); }));
    const auto first = center(control("messageMenuTarget_b"));
    auto *timeline = window->findChild<QObject *>(QStringLiteral("mockTimeline"));
    CHECK(timeline);
    const auto before = timeline->property("contentY").toReal();
    TouchSequence swipe(window, touchscreen);
    const QPoint start = first.toPoint() + QPoint(0, 100);
    swipe.press(0, start, window).commit();
    swipe.move(0, start - QPoint(0, 35), window).commit();
    swipe.move(0, start - QPoint(0, 90), window).commit();
    swipe.release(0, start - QPoint(0, 90), window).commit();
    CHECK(await([&] { return timeline->property("contentY").toReal() > before + 10; }) && !opened());
    CHECK(QMetaObject::invokeMethod(timeline, "positionViewAtBeginning"));
    CHECK(await([&] { return control("messageMenuTarget_b") && center(control("messageMenuTarget_b")).y() > 0; }));
    const auto touch = center(control("messageMenuTarget_b")).toPoint();
    touchTap(window, touch, touchscreen);
    settleLayout();
    CHECK(!opened());
    TouchSequence canceledHold(window, touchscreen);
    canceledHold.press(0, touch, window).commit();
    QElapsedTimer holdClock;
    holdClock.start();
    CHECK(await([&] { return holdClock.elapsed() > 730; }) && !opened());
    canceledHold.move(0, touch + QPoint(100, 30), window).commit();
    canceledHold.release(0, touch + QPoint(100, 30), window).commit();
    settleLayout();
    CHECK(!opened());
    TouchSequence hold(window, touchscreen);
    hold.press(0, touch, window).commit();
    holdClock.restart();
    CHECK(await([&] { return holdClock.elapsed() > 730; }) && !opened());
    hold.release(0, touch, window).commit();
    CHECK(await(opened) && picker->property("targetId").toString() == "b" && control("messageMenuReact"));
    settleLayout();
    touchTap(window, center(control("messageMenuReact")), touchscreen);
    CHECK(await([&] { return control("reactionChoice_0"); }));
    settleLayout();
    touchTap(window, center(control("reactionChoice_0")), touchscreen);
    CHECK(await([&] { return !opened(); }) && count() == 3
          && window->property("submittedId").toString() == "b"
          && window->property("submittedEmoji").toString().isEmpty());

    window->setProperty("rows", QVariantList{QVariantMap{{"messageId", "voice"}, {"kind", "voice"},
        {"outgoing", true}, {"delivery", "accepted"}, {"name", "clip.wav"}, {"archivePath", "local clip"},
        {"seenBy", QVariantList{QVariantMap{{"id", "reader"}, {"name", "<Alice>"}}}}}});
    CHECK(await([&] { return control("messageMenuTarget_voice"); }));
    CHECK(await([&] { return control("playVoiceNoteButton") && control("voiceNoteMessageMenu"); }));
    CHECK(control("playVoiceNoteButton")->property("symbol").toString() == "play");
    CHECK(click("playVoiceNoteButton") && await([&] { return playback->property("playbackState") == "playing"; }));
    CHECK(control("playVoiceNoteButton")->property("symbol").toString() == "pause");
    CHECK(click("playVoiceNoteButton") && await([&] { return playback->property("playbackState") == "paused"; }));
    playback->setProperty("playbackPosition", 3520);
    CHECK(click("stopVoiceNoteButton") && await([&] { return playback->property("playbackState") == "idle"; }));
    CHECK(playback->property("playbackPosition").toReal() == 0);
    CHECK(click("voiceNoteMessageMenu") && await(opened));
    CHECK(!control("messageMenuCopy") && control("messageMenuSave") && control("messageMenuSeen"));
    CHECK(click("messageMenuSeen") && await([&] { return control("messageMenuReaders"); }));
    CHECK(control("messageMenuReaders")->property("text").toString() == "<Alice>");
    CHECK(click("closeReactionPicker") && await([&] { return !opened(); }));
    CHECK(openMenu("messageMenuTarget_voice"));
    CHECK(await([&] { return control("messageMenuSave") && control("messageMenuSave")->isEnabled(); }));
    CHECK(click("messageMenuSave"));
    CHECK(await([&] { return !opened(); }));
    CHECK(window->property("savedName").toString() == "clip.wav");
    CHECK(openMenu("messageMenuTarget_voice"));
    CHECK(click("messageMenuOpenWith") && await([&] { return !opened(); }));
    CHECK(window->property("openedWithName").toString() == "clip.wav");
    CHECK(openMenu("messageMenuTarget_voice"));
    CHECK(await([&] { return control("messageMenuQuickSave") && control("messageMenuQuickSave")->isEnabled(); }));
    CHECK(control("messageMenuQuickSave")->property("text").toString() == "Save to Music");
    CHECK(click("messageMenuQuickSave") && await([&] { return !opened(); }));
    CHECK(window->property("quickSavedName").toString() == "clip.wav");
    CHECK(openMenu("messageMenuTarget_voice"));
    CHECK(click("messageMenuForward") && await([&] { return control("messageForwardCopy"); }));
    CHECK(click("messageForwardCopy"));
    CHECK(await([&] { return !opened() && window->property("forwardingRequests").toInt() == 3; }));
    CHECK(window->property("forwardedSource").toString() == "voice"
          && window->property("forwardedSender").toString().isEmpty());
    CHECK(await(chooserOpened) && chooser->setProperty("destination", 0));
    CHECK(await([&] { return control("shareConfirmDestination") && control("shareConfirmDestination")->isEnabled(); }));
    CHECK(click("shareConfirmDestination") && await([&] { return !chooserOpened(); }));
    CHECK(window->property("forwardingSubmissions").toInt() == 2
          && window->property("forwardedKind").toString() == "voice"
          && window->property("forwardedSender").toString().isEmpty());
    CHECK(openMenu("messageMenuTarget_voice"));
    window->setProperty("conversation", "room:another");
    CHECK(await([&] { return !opened(); }) && count() == 3);
    // Right-click enters selection; ordinary clicks add rows. Mixed ownership
    // must not expose bulk Delete for everyone or delete without confirmation.
    const QVariantMap ownA{{"messageId", "a"}, {"outgoing", true}, {"delivery", "sent"}, {"text", "Mine"}};
    const QVariantMap ownB{{"messageId", "b"}, {"outgoing", true}, {"delivery", "read"}, {"text", "Also mine"}};
    const QVariantMap theirs{{"messageId", "c"}, {"outgoing", false}, {"text", "From another user"}};
    auto *selection = window->findChild<QObject *>(QStringLiteral("chatMessageSelection"));
    CHECK(selection);
    const auto selected = [&] { return selection->property("ids").toList().size(); };
    window->setProperty("rows", QVariantList{ownA, ownB, theirs});
    CHECK(await([&] { return control("messageMenuTarget_a"); }));
    CHECK(openMenu("messageMenuTarget_a"));
    CHECK(click("messageMenuSelect") && await([&] { return !opened() && selected() == 1; }));
    settleLayout();
    touchTap(window, center(control("messageMenuTarget_c")), touchscreen);
    CHECK(await([&] { return selected() == 2; }));
    CHECK(click("deleteSelectedMessages") && await([&] { return control("bulkDeleteForMe"); }));
    CHECK(!control("bulkDeleteForEveryone") && window->property("deletedLocally").toList().isEmpty());
    CHECK(click("bulkDeleteForMe"));
    CHECK(await([&] {
        return selected() == 0 && !selection->property("confirming").toBool();
    }));
    CHECK(window->property("deletedLocally").toStringList() == QStringList({"a", "c"}));
    CHECK(window->property("rows").toList() == QVariantList({ownB}));

    // Linked/Room transport may take one request at a time. Never start B
    // before acknowledgement of A, and keep the failed row selected.
    window->setProperty("rows", QVariantList{ownA, ownB});
    window->setProperty("relayDeletes", true);
    CHECK(await([&] { return control("messageMenuTarget_a"); }));
    CHECK(openMenu("messageMenuTarget_a"));
    CHECK(click("messageMenuSelect") && await([&] { return !opened() && selected() == 1; }));
    CHECK(click("messageMenuTarget_b") && await([&] { return selected() == 2; }));
    CHECK(click("deleteSelectedMessages") && await([&] { return control("bulkDeleteForEveryone"); }));
    CHECK(click("bulkDeleteForEveryone"));
    CHECK(window->property("submittedDeletes").toStringList() == QStringList({"a"}));
    CHECK(QMetaObject::invokeMethod(window, "finishDelete", Q_ARG(QVariant, QString("a")), Q_ARG(QVariant, true)));
    CHECK(await([&] { return window->property("submittedDeletes").toStringList() == QStringList({"a", "b"}); }));
    CHECK(QMetaObject::invokeMethod(window, "finishDelete", Q_ARG(QVariant, QString("b")), Q_ARG(QVariant, false)));
    CHECK(await([&] { return selected() == 1 && !selection->property("notice").toString().isEmpty(); }));
    window->setProperty("conversation", "room:different");
    CHECK(await([&] { return selected() == 0 && !selection->property("confirming").toBool(); }));
    auto *search = window->findChild<QObject *>(QStringLiteral("selectionTestSearch"));
    CHECK(search && QMetaObject::invokeMethod(search, "open"));
    CHECK(await([&] { return control("conversationSearchTypes"); }));
    auto *combo = control("conversationSearchTypes");
    auto *comboSurface = combo->property("background").value<QObject *>();
    CHECK(comboSurface && comboSurface->property("color") == window->property("raised"));
    // Changing the active theme while the search popup is open updates the
    // closed field, menu surface, and row immediately.
    CHECK(window->setProperty("raised", QColor("#091b0a")));
    CHECK(window->setProperty("sidebar", QColor("#010f00")));
    CHECK(window->setProperty("ink", QColor("#ebffeb")));
    CHECK(await([&] { return comboSurface->property("color").value<QColor>() == QColor("#091b0a"); }));
    CHECK(click("conversationSearchTypes") && await([&] { return control("conversationSearchType_2"); }));
    auto *menu = combo->property("popup").value<QObject *>();
    auto *menuSurface = menu ? menu->property("background").value<QObject *>() : nullptr;
    auto *menuRow = control("conversationSearchType_2");
    auto *menuText = menuRow ? menuRow->property("contentItem").value<QObject *>() : nullptr;
    CHECK(menuSurface && menuSurface->property("color").value<QColor>() == QColor("#010f00"));
    CHECK(menuText && menuText->property("color").value<QColor>() == QColor("#ebffeb"));
    CHECK(click("conversationSearchType_2"));
    CHECK(await([&] { return combo->property("currentIndex").toInt() == 2; }));
    CHECK(QMetaObject::invokeMethod(search, "close"));
    CHECK(await([&] { return !search->property("opened").toBool(); }));
    window->setProperty("rows", QVariantList{QVariantMap{{"messageId", "a"}, {"kind", "text"},
        {"text", "Hello"}, {"pinnedLocal", true}, {"myReaction", QString::fromUtf8("👍")}}});
    CHECK(await([&] { return control("messageText_a"); }));
    settleLayout();
    touchTap(window, center(control("messageText_a")), touchscreen);
    touchTap(window, center(control("messageText_a")), touchscreen);
    CHECK(await([&] { return window->property("quickLikes").toInt() == 1; }));
    settleLayout();
    auto *badge = findVisible(window->contentItem(), QString::fromUtf8("reactionBadge_👍"));
    CHECK(badge);
    mouseClick(window, center(badge));
    CHECK(await([&] { return window->property("removedReactions").toInt() == 1; }));
    auto *pins = window->findChild<QObject *>(QStringLiteral("testPins"));
    CHECK(pins && QMetaObject::invokeMethod(pins, "open"));
    CHECK(await([&] { return control("conversationResult_a"); }));
    CHECK(click("conversationResult_a"));
    CHECK(await([&] { return window->property("pinnedChoice").toString() == "a"; }));
    CHECK(QMetaObject::invokeMethod(pins, "open"));
    CHECK(await([&] { return control("unpinLocal_a"); }));
    CHECK(click("unpinLocal_a"));
    CHECK(await([&] { return window->property("removedPin").toString() == "a" && !control("unpinLocal_a"); }));
    return 0;
}
