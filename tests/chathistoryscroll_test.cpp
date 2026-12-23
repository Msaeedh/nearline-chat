#include <cmath>
#include <functional>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>

namespace {
bool await(const std::function<bool()> &condition, int timeout = 1500) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeout) {
        QCoreApplication::processEvents();
        if (condition()) return true;
        QThread::msleep(8);
    }
    return condition();
}
QVariantList rows(const QString &prefix, int count) {
    QVariantList list;
    for (int i = 0; i < count; ++i)
        list << QVariantMap{{"messageId", prefix + QString::number(i)}, {"height", 24 + i % 5 * 9}};
    return list;
}
void mouseClick(QQuickWindow *window, const QPointF &position, Qt::MouseButton button = Qt::LeftButton) {
    const auto global = window->mapToGlobal(position.toPoint());
    QMouseEvent down(QEvent::MouseButtonPress, position, global, button, button, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &down);
    QMouseEvent up(QEvent::MouseButtonRelease, position, global, button, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &up);
}
void mouseMove(QQuickWindow *window, const QPointF &position) {
    const auto global = window->mapToGlobal(position.toPoint());
    QMouseEvent move(QEvent::MouseMove, position, global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &move);
}
}
#define CHECK(condition) do { if (!(condition)) { qCritical("Chat history scroll failed at line %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.load(QUrl(QStringLiteral("qrc:/nearline/tests/ChatHistoryScrollFixture.qml")));
    CHECK(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    CHECK(window && window->contentItem());
    auto *list = window->findChild<QQuickItem *>("history");
    auto *scroll = window->findChild<QQuickItem *>("scroll");
    CHECK(list && scroll);
    auto bottom = [&] { return list->property("atYEnd").toBool(); };
    auto count = [&] { return list->property("count").toInt(); };
    auto seek = [&](int index, int offset) {
        return QMetaObject::invokeMethod(window, "seek", Q_ARG(QVariant, index), Q_ARG(QVariant, offset));
    };
    auto anchored = [&](const QString &id, int offset) {
        QVariant visibleId, visibleOffset;
        QMetaObject::invokeMethod(window, "visibleId", Q_RETURN_ARG(QVariant, visibleId));
        QMetaObject::invokeMethod(window, "visibleOffset", Q_RETURN_ARG(QVariant, visibleOffset));
        return visibleId.toString() == id && std::abs(visibleOffset.toDouble() - offset) <= 1;
    };

    auto first = rows("a", 48);
    window->setProperty("rows", first);
    CHECK(await([&] { return count() == 48 && bottom() && !scroll->isVisible(); }));
    first.append(rows("fresh", 1));
    window->setProperty("rows", first);
    CHECK(await([&] { return count() == 49 && bottom(); }));

    CHECK(seek(18, -12) && await([&] { return anchored("a18", -12); }));
    auto updated = first.at(2).toMap();
    updated.insert("height", 130);
    updated.insert("delivery", "read");
    first[2] = updated;
    auto receiptApplied = [&] {
        return scroll->property("displayedRows").toList()[2].toMap().value("delivery").toString() == "read";
    };
    window->setProperty("rows", first);
    CHECK(await(receiptApplied) && anchored("a18", -12));
    auto delegateSerial = [&] {
        QVariant serial;
        QMetaObject::invokeMethod(window, "delegateSerial", Q_RETURN_ARG(QVariant, serial), Q_ARG(QVariant, 18));
        return serial.toInt();
    };
    const auto visibleDelegate = delegateSerial();
    updated = first.at(18).toMap();
    updated.insert("delivery", "seen");
    first[18] = updated;
    window->setProperty("rows", first);
    CHECK(await([&] {
        return scroll->property("displayedRows").toList()[18].toMap().value("delivery").toString() == "seen";
    }));
    CHECK(visibleDelegate > 0 && visibleDelegate == delegateSerial() && anchored("a18", -12));
    // Pin metadata updates in place, without jumping or recreating the visible row.
    for (const bool pinned : {true, false}) {
        updated = first.at(18).toMap();
        updated.insert("pinnedLocal", pinned);
        first[18] = updated;
        window->setProperty("rows", first);
        CHECK(await([&] {
            const auto row = scroll->property("displayedRows").toList()[18].toMap();
            return row.contains("pinnedLocal") && row.value("pinnedLocal").toBool() == pinned;
        }));
        CHECK(visibleDelegate == delegateSerial() && anchored("a18", -12));
    }
    first << QVariantMap{{"messageId", "new-not-at-bottom"}, {"height", 76}};
    window->setProperty("rows", first);
    CHECK(await([&] { return count() == 50 && anchored("a18", -12); }));

    const auto second = rows("b", 34);
    window->setProperty("conversation", "two");
    window->setProperty("rows", second);
    CHECK(await([&] { return count() == 34 && bottom(); }));
    CHECK(seek(5, -4) && await([&] { return anchored("b5", -4); }));
    window->setProperty("conversation", "one");
    window->setProperty("rows", first);
    CHECK(await([&] { return count() == 50 && anchored("a18", -12); }));
    window->setProperty("rows", second);
    window->setProperty("conversation", "two");
    CHECK(await([&] { return count() == 34 && anchored("b5", -4); }));
    window->setProperty("conversation", "");
    CHECK(await([&] { return count() == 0 && !scroll->isVisible(); }));
    window->setProperty("conversation", "two");
    CHECK(await([&] { return count() == 34 && anchored("b5", -4); }));

    CHECK(scroll->width() >= 44 && scroll->height() >= 44);
    const auto center = scroll->mapToScene(QPointF(scroll->width() / 2, scroll->height() / 2));
    mouseClick(window, center);
    CHECK(await(bottom) && !scroll->isVisible() && window->property("jumps").toInt() == 1);
    window->setHeight(270); // E.g. a mobile keyboard shrinks the timeline.
    CHECK(await([&] { return list->height() == 240 && bottom(); }));
    CHECK(seek(5, -4) && await([&] { return anchored("b5", -4); }));
    auto removed = second;
    removed.removeAt(5);
    window->setProperty("rows", removed);
    CHECK(await([&] { return count() == 33 && bottom(); }));
    // A long unread run opens at its first unread row, not at the last
    // message. A receipt update stays anchored and preserves the divider.
    auto unread = rows("u", 48);
    for (int i = 12; i < unread.size(); ++i) {
        auto row = unread[i].toMap();
        row.insert("homeUnread", true);
        unread[i] = row;
    }
    const auto boundary = [&] { return scroll->property("unreadBoundary").toString(); };
    window->setProperty("conversation", "unread");
    window->setProperty("rows", unread);
    CHECK(await([&] { return boundary() == "u12" && anchored("u12", 0) && scroll->isVisible(); }));
    for (int i = 12; i < 19; ++i) {
        auto row = unread[i].toMap();
        row.remove("homeUnread");
        unread[i] = row;
    }
    window->setProperty("rows", unread);
    CHECK(await([&] { return !scroll->property("displayedRows").toList()[12].toMap().contains("homeUnread"); }));
    CHECK(boundary() == "u12" && anchored("u12", 0));
    window->setProperty("conversation", "");
    CHECK(await([&] { return count() == 0; }));
    window->setProperty("conversation", "unread");
    CHECK(await([&] { return boundary() == "u19" && anchored("u19", 0) && scroll->isVisible(); }));
    // A cold conversation never shows the previous conversation's rows while
    // awaiting its first batch, and it positions the batch at the unread marker.
    window->setProperty("rows", QVariantList{});
    window->setProperty("conversation", "delayed");
    CHECK(await([&] { return count() == 0 && list->opacity() == 0; }));
    window->setProperty("rows", unread);
    CHECK(await([&] { return list->opacity() == 1 && anchored("u19", 0); }));

    auto *autoscroll = window->findChild<QQuickItem *>("autoScroll");
    CHECK(autoscroll);
    window->requestActivate();
    CHECK(await([&] { return autoscroll->isVisible(); }));
    const auto origin = list->mapToScene(QPointF(list->width() * 0.6, list->height() * 0.5));
    const auto before = list->property("contentY").toDouble();
    mouseClick(window, origin, Qt::MiddleButton);
    CHECK(await([&] { return autoscroll->property("scrolling").toBool(); }));
    mouseMove(window, origin + QPointF(0, 80));
    CHECK(await([&] { return list->property("contentY").toDouble() > before + 20; }));
    const auto afterDown = list->property("contentY").toDouble();
    mouseMove(window, origin - QPointF(0, 80));
    CHECK(await([&] { return list->property("contentY").toDouble() < afterDown - 20; }));
    mouseClick(window, origin, Qt::MiddleButton);
    CHECK(await([&] { return !autoscroll->property("scrolling").toBool(); }));
    CHECK(QMetaObject::invokeMethod(scroll, "jumpToLatest") && await(bottom));
    window->setHeight(250);
    window->setProperty("conversation", "switch-during-resize");
    CHECK(await([&] { return count() == 48 && anchored("u19", 0); }));
    // Keep an open chat selected while the window deactivates. A burst can
    // arrive before the window resumes; no hidden row should be marked read.
    auto live = rows("live", 48);
    window->setProperty("conversation", "live");
    window->setProperty("rows", live);
    window->setProperty("trackReads", true);
    CHECK(await(bottom));
    window->setProperty("chatForeground", false);
    for (int i = 48; i < 68; ++i)
        live << QVariantMap{{"messageId", "live" + QString::number(i)}, {"homeUnread", true},
                            {"height", 52}};
    window->setProperty("rows", live);
    CHECK(await([&] { return count() == 68; }));
    QElapsedTimer away;
    away.start();
    CHECK(await([&] { return away.elapsed() > 525; }));
    CHECK(window->property("reportedIds").toList().isEmpty());
    window->setProperty("chatForeground", true);
    CHECK(await([&] { return boundary() == "live48" && anchored("live48", 0); }));
    CHECK(await([&] { return window->property("reportedIds").toList().contains("live48"); }));
    CHECK(!window->property("reportedIds").toList().contains("live67"));
    // If the user was reading an older section, update the divider but
    // leave the viewport at that older message and offset.
    CHECK(seek(18, -12) && await([&] { return anchored("live18", -12); }));
    window->setProperty("chatForeground", false);
    live << QVariantMap{{"messageId", "live68"}, {"homeUnread", true}, {"height", 52}};
    for (int i = 48; i < 68; ++i) {
        auto row = live[i].toMap();
        row.remove("homeUnread");
        live[i] = row;
    }
    window->setProperty("rows", live);
    CHECK(await([&] { return count() == 69; }));
    window->setProperty("chatForeground", true);
    CHECK(await([&] { return boundary() == "live68" && anchored("live18", -12); }));
    const auto jumpToReply = [&](const char *id, int index) {
        return QMetaObject::invokeMethod(scroll, "jumpToReply", Q_ARG(QVariant, QVariant(id)),
            Q_ARG(QVariant, QVariant(index)));
    };
    CHECK(seek(18, -12) && await([&] { return anchored("live18", -12); }));
    CHECK(jumpToReply("live5", 5));
    CHECK(scroll->property("highlightedMessageId").toString() == "live5" && !anchored("live18", -12));
    CHECK(QMetaObject::invokeMethod(scroll, "goDown") && await([&] { return anchored("live18", -12); }));
    CHECK(QMetaObject::invokeMethod(scroll, "goDown") && await(bottom));
    CHECK(jumpToReply("live2", 2));
    for (int i = 69; i < 80; ++i)
        live << QVariantMap{{"messageId", "live" + QString::number(i)}, {"height", 52}};
    window->setProperty("rows", live);
    CHECK(await([&] { return count() == 80; }));
    CHECK(QMetaObject::invokeMethod(scroll, "goDown") && await([&] { return !bottom(); }));
    CHECK(QMetaObject::invokeMethod(scroll, "goDown") && await(bottom));
    const auto highlight = [&](const char *id) {
        return QMetaObject::invokeMethod(scroll, "highlightReply", Q_ARG(QVariant, QVariant(id)));
    };
    CHECK(highlight("live5") && scroll->property("highlightedMessageId").toString() == "live5");
    CHECK(highlight("live6") && scroll->property("highlightedMessageId").toString() == "live6");
    CHECK(await([&] { return scroll->property("highlightedMessageId").toString().isEmpty(); }, 2800));
    CHECK(highlight("live68"));
    window->setProperty("conversation", "other-room");
    CHECK(scroll->property("highlightedMessageId").toString().isEmpty());
    const auto longBody = QStringLiteral("Nearline long text. ").repeated(100).trimmed();
    auto longRows = rows("long", 3);
    auto longRow = longRows[0].toMap();
    longRow["text"] = longBody;
    longRows[0] = longRow;
    window->setProperty("conversation", "long-message");
    window->setProperty("rows", longRows);
    CHECK(await([&] { return count() == 3; }));
    CHECK(seek(0, 0));
    const auto longShown = [&] {
        QVariant value;
        QMetaObject::invokeMethod(window, "messageTextAt", Q_RETURN_ARG(QVariant, value), Q_ARG(QVariant, 0));
        return value.toString();
    };
    const auto collapsed = [&] {
        QVariant value;
        QMetaObject::invokeMethod(window, "messageCollapsedAt", Q_RETURN_ARG(QVariant, value), Q_ARG(QVariant, 0));
        return value.toBool();
    };
    CHECK(await(collapsed));
    CHECK(!longShown().isEmpty() && longShown().size() <= 201);
    CHECK(QMetaObject::invokeMethod(scroll, "toggleMessageExpansion", Q_ARG(QVariant, QString("long0"))));
    CHECK(await([&] { return longShown() == longBody; }));
    longRow["delivery"] = "read";
    longRows[0] = longRow;
    window->setProperty("rows", longRows);
    CHECK(await([&] { return scroll->property("displayedRows").toList()[0].toMap().value("delivery") == "read"; }));
    CHECK(longShown() == longBody);
    CHECK(QMetaObject::invokeMethod(scroll, "toggleMessageExpansion", Q_ARG(QVariant, QString("long0"))));
    CHECK(await(collapsed));
    return 0;
}
