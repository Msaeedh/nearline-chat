#pragma once

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTranslator>

// QML labels use qsTr() so changing the installed translator updates bindings
// in the existing scene. The reviewed dictionary is shipped as a Qt resource.
class PreferencesTranslator final : public QTranslator {
public:
    explicit PreferencesTranslator(QObject *parent = nullptr) : QTranslator(parent) {
        QFile catalog(QStringLiteral(":/nearline/qml/i18n/fa.json"));
        if (!catalog.open(QIODevice::ReadOnly)) return;
        const auto entries = QJsonDocument::fromJson(catalog.readAll()).object();
        for (auto entry = entries.begin(); entry != entries.end(); ++entry)
            if (entry.value().isString())
                persian_.insert(entry.key(), entry.value().toString());
    }

    bool isEmpty() const override { return persian_.isEmpty(); }

    QString translate(const char *, const char *sourceText, const char *, int = -1) const override {
        if (!sourceText) return {};
        return persian_.value(QString::fromUtf8(sourceText));
    }

private:
    QHash<QString, QString> persian_;
};
