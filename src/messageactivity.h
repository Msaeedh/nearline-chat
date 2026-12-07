#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <utility>

// Short-lived message metadata for a single authenticated private room. Only
// its author and peers to whom it was actually offered can query or update it.
class MessageActivity final {
public:
    QPair<QString, QString> messageScope(const QString &author, const QString &id) const {
        const auto row = rows_.constFind(author + id);
        return row != rows_.cend() ? qMakePair(row->recipient, row->kind) : QPair<QString, QString>{};
    }

    bool roomContains(const QString &author, const QString &id) const {
        const auto row = rows_.constFind(author + id);
        return row != rows_.cend() && row->recipient == QStringLiteral("@room");
    }

    void trim(qint64 now, qint64 ttl) {
        for (auto it = rows_.begin(); it != rows_.end();)
            it = now - it->time >= ttl ? rows_.erase(it) : std::next(it);
    }

    void remember(const QJsonObject &item, const QString &recipient, qint64 now) {
        const auto key = topic(item);
        if (key.isEmpty() || rows_.contains(key)) return;
        if (rows_.size() >= 256) {
            const auto oldest = std::min_element(rows_.begin(), rows_.end(),
                [](const Row &a, const Row &b) { return a.time < b.time; });
            rows_.erase(oldest);
        }
        Row fresh;
        fresh.recipient = recipient;
        fresh.kind = item.value("kind").toString();
        fresh.time = now;
        rows_.insert(key, fresh);
    }

    void offered(const QJsonObject &item, const QString &identity) {
        auto row = rows_.find(topic(item));
        if (row != rows_.end() && row->delivered.size() < maxPeople) row->delivered.insert(identity);
    }

    QJsonObject sync(const QJsonObject &body, const QString &identity, const QString &name, bool roomChat) {
        if (!body.value("messageActivitySupported").isBool()
            || !body.value("messageActivitySupported").toBool()) return {};
        const auto mutations = body.value("activityOps").toArray();
        const auto watches = body.value("activityWatch").toArray();
        auto visible = [&](const QJsonObject &item) -> Row * {
            const auto author = item.value("author").toString(), id = item.value("id").toString();
            if (!validId(author) || !validId(id) || !item.value("room").isBool()) return nullptr;
            const bool group = item.value("room").toBool();
            auto row = rows_.find(author + id);
            if (row == rows_.end() || group != (row->recipient == "@room") || (group && !roomChat)
                || (identity != author && !row->delivered.contains(identity))) return nullptr;
            return &row.value();
        };
        for (int i = 0; i < qMin(qsizetype(32), mutations.size()); ++i) {
            const auto item = mutations.at(i).toObject();
            auto *row = visible(item);
            if (!row) continue;
            if (item.value("seen").toBool() && identity != item.value("author").toString()
                && !row->seen.contains(identity) && row->seen.size() < maxPeople) {
                row->seen.insert(identity, name);
                ++row->revision;
            }
            if (!item.value("emoji").isString()) continue;
            const auto emoji = item.value("emoji").toString();
            const auto previous = row->reactions.constFind(identity);
            if (emoji.isEmpty()) {
                if (previous != row->reactions.cend()) {
                    row->reactions.remove(identity);
                    ++row->revision;
                }
            } else if (validEmoji(emoji) && (previous != row->reactions.cend() || row->reactions.size() < maxPeople)
                && (previous == row->reactions.cend() || previous.value() != qMakePair(name, emoji))) {
                row->reactions.insert(identity, qMakePair(name, emoji));
                ++row->revision;
            }
        }
        QJsonArray updates;
        for (int i = 0; i < qMin(qsizetype(32), watches.size()); ++i) {
            const auto target = watches.at(i).toObject();
            const auto *row = visible(target);
            if (!row || row->revision == 0 || target.value("revision").toInteger() == row->revision) continue;
            QJsonArray seen, reactions;
            for (auto it = row->seen.cbegin(); it != row->seen.cend(); ++it)
                seen.append(QJsonObject{{"id", it.key()}, {"name", it.value()}});
            for (auto it = row->reactions.cbegin(); it != row->reactions.cend(); ++it)
                reactions.append(QJsonObject{{"id", it.key()}, {"name", it.value().first}, {"emoji", it.value().second}});
            const auto author = target.value("author").toString();
            updates.append(QJsonObject{{"author", author}, {"id", target.value("id")}, {"room", target.value("room")},
                {"peer", row->recipient == "@room" ? QString{} : (identity == author ? row->recipient : author)},
                {"seenBy", seen}, {"reactions", reactions}, {"revision", row->revision}});
        }
        return {{"messageActivitySupported", true}, {"messageActivity", updates}};
    }

private:
    struct Row {
        QString recipient, kind;
        qint64 time = 0, revision = 0;
        QSet<QString> delivered;
        QHash<QString, QString> seen;
        QHash<QString, QPair<QString, QString>> reactions;
    };
    static constexpr int maxPeople = 16;
    static QString topic(const QJsonObject &item) {
        const auto author = item.value("from").toString();
        if (item.value("kind").toString() == "file-part") {
            if (item.value("index").toInteger() + 1 != item.value("total").toInteger()) return {};
            return author + item.value("transfer").toString();
        }
        return author + item.value("id").toString();
    }
    static bool validId(const QString &value) {
        static const QRegularExpression id(QStringLiteral("\\A[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\\z"));
        return id.match(value).hasMatch();
    }
    static bool validEmoji(const QString &value) {
        static const QStringList emoji{QStringLiteral("👍"), QStringLiteral("❤️"), QStringLiteral("😂"),
            QStringLiteral("😮"), QStringLiteral("😢"), QStringLiteral("🎉"), QStringLiteral("🔥"), QStringLiteral("👎")};
        return emoji.contains(value);
    }
    QHash<QString, Row> rows_;
};
