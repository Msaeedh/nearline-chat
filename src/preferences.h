#pragma once

#include <QObject>
#include <QSettings>
#include <QString>

class Preferences final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged FINAL)
    Q_PROPERTY(QString paletteName READ paletteName WRITE setPaletteName NOTIFY paletteNameChanged FINAL)
    Q_PROPERTY(bool sendOnEnter READ sendOnEnter WRITE setSendOnEnter NOTIFY sendOnEnterChanged FINAL)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY reduceMotionChanged FINAL)
public:
    explicit Preferences(QObject *parent = nullptr) : QObject(parent) {
        const auto mode = settings_.value(QStringLiteral("appearance/theme")).toString();
        mode_ = mode == QStringLiteral("light") ? mode : QStringLiteral("dark");
        const auto palette = settings_.value(QStringLiteral("appearance/palette")).toString();
        if (validPalette(palette)) palette_ = palette;
        sendOnEnter_ = settings_.value(QStringLiteral("input/sendOnEnter"), true).toBool();
        reduceMotion_ = settings_.value(QStringLiteral("appearance/reduceMotion"), false).toBool();
    }

    QString themeMode() const { return mode_; }
    QString paletteName() const { return palette_; }

    void setThemeMode(const QString &mode) {
        if ((mode != QStringLiteral("light") && mode != QStringLiteral("dark")) || mode == mode_) return;
        mode_ = mode;
        settings_.setValue(QStringLiteral("appearance/theme"), mode_);
        emit themeModeChanged();
    }

    void setPaletteName(const QString &palette) {
        if (!validPalette(palette) || palette == palette_) return;
        palette_ = palette;
        settings_.setValue(QStringLiteral("appearance/palette"), palette_);
        emit paletteNameChanged();
    }

    bool sendOnEnter() const { return sendOnEnter_; }
    bool reduceMotion() const { return reduceMotion_; }

    void setSendOnEnter(bool enabled) {
        if (sendOnEnter_ == enabled) return;
        sendOnEnter_ = enabled;
        settings_.setValue(QStringLiteral("input/sendOnEnter"), enabled);
        emit sendOnEnterChanged();
    }

    void setReduceMotion(bool enabled) {
        if (reduceMotion_ == enabled) return;
        reduceMotion_ = enabled;
        settings_.setValue(QStringLiteral("appearance/reduceMotion"), enabled);
        emit reduceMotionChanged();
    }

signals:
    void sendOnEnterChanged();
    void reduceMotionChanged();
    void themeModeChanged();
    void paletteNameChanged();

private:
    static bool validPalette(const QString &palette) {
        return palette == QStringLiteral("aurora") || palette == QStringLiteral("ember")
            || palette == QStringLiteral("iris");
    }

    QSettings settings_;
    bool sendOnEnter_ = true;
    bool reduceMotion_ = false;
    QString mode_ = QStringLiteral("dark");
    QString palette_ = QStringLiteral("aurora");
};
