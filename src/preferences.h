#pragma once

#include "profilephoto.h"

#include <QObject>
#include <QtMinMax>
#include <QSettings>
#include <QString>

class Preferences final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool notifyHostOnline READ notifyHostOnline WRITE setNotifyHostOnline NOTIFY notifyHostOnlineChanged FINAL)
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged FINAL)
    Q_PROPERTY(QString paletteName READ paletteName WRITE setPaletteName NOTIFY paletteNameChanged FINAL)
    Q_PROPERTY(bool sendOnEnter READ sendOnEnter WRITE setSendOnEnter NOTIFY sendOnEnterChanged FINAL)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY reduceMotionChanged FINAL)
    Q_PROPERTY(QUrl profilePhoto READ profilePhoto NOTIFY profilePhotoChanged FINAL)
    Q_PROPERTY(QUrl draftProfilePhoto READ draftProfilePhoto NOTIFY draftProfilePhotoChanged FINAL)
    Q_PROPERTY(bool showMessageTime READ showMessageTime WRITE setShowMessageTime NOTIFY showMessageTimeChanged FINAL)
    Q_PROPERTY(bool compactMessages READ compactMessages WRITE setCompactMessages NOTIFY compactMessagesChanged FINAL)
    Q_PROPERTY(int chatFontSize READ chatFontSize WRITE setChatFontSize NOTIFY chatFontSizeChanged FINAL)
    Q_PROPERTY(bool profilePhotoShared READ profilePhotoShared WRITE setProfilePhotoShared NOTIFY profilePhotoSharedChanged FINAL)
public:
    explicit Preferences(QObject *parent = nullptr) : QObject(parent) {
        const auto mode = settings_.value(QStringLiteral("appearance/theme")).toString();
        mode_ = validTheme(mode) ? mode : QStringLiteral("dark");
        chatFontSize_ = qBound(12, settings_.value(QStringLiteral("input/chatFontSize"), 15).toInt(), 24);
        showMessageTime_ = settings_.value(QStringLiteral("input/showMessageTime"), true).toBool();
        compactMessages_ = settings_.value(QStringLiteral("input/compactMessages"), false).toBool();
        profilePhotoShared_ = settings_.value(QStringLiteral("profile/sharePhoto"), false).toBool();
        const auto palette = settings_.value(QStringLiteral("appearance/palette")).toString();
        if (validPalette(palette)) palette_ = palette;
        sendOnEnter_ = settings_.value(QStringLiteral("input/sendOnEnter"), true).toBool();
        reduceMotion_ = settings_.value(QStringLiteral("appearance/reduceMotion"), false).toBool();
        savedPhoto_ = NearlineProfilePhoto::load();
    }

    bool notifyHostOnline() const { return settings_.value(QStringLiteral("alerts/notifyHostOnline"), true).toBool(); }
    void setNotifyHostOnline(bool enabled) {
        if (notifyHostOnline() == enabled) return;
        settings_.setValue(QStringLiteral("alerts/notifyHostOnline"), enabled);
        emit notifyHostOnlineChanged();
    }

    QString themeMode() const { return mode_; }
    QString paletteName() const { return palette_; }

    void setThemeMode(const QString &mode) {
        if (!validTheme(mode) || mode == mode_) return;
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
    int chatFontSize() const { return chatFontSize_; }
    bool showMessageTime() const { return showMessageTime_; }
    bool compactMessages() const { return compactMessages_; }

    void setShowMessageTime(bool enabled) {
        if (showMessageTime_ == enabled) return;
        showMessageTime_ = enabled;
        settings_.setValue(QStringLiteral("input/showMessageTime"), enabled);
        emit showMessageTimeChanged();
    }

    void setCompactMessages(bool enabled) {
        if (compactMessages_ == enabled) return;
        compactMessages_ = enabled;
        settings_.setValue(QStringLiteral("input/compactMessages"), enabled);
        emit compactMessagesChanged();
    }
    bool profilePhotoShared() const { return profilePhotoShared_; }

    void setChatFontSize(int px) {
        px = qBound(12, px, 24);
        if (chatFontSize_ == px) return;
        chatFontSize_ = px;
        settings_.setValue(QStringLiteral("input/chatFontSize"), px);
        emit chatFontSizeChanged();
    }

    void setProfilePhotoShared(bool enabled) {
        if (profilePhotoShared_ == enabled) return;
        profilePhotoShared_ = enabled;
        settings_.setValue(QStringLiteral("profile/sharePhoto"), enabled);
        emit profilePhotoSharedChanged();
    }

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

    QUrl profilePhoto() const { return NearlineProfilePhoto::imageUrl(savedPhoto_); }
    QUrl draftProfilePhoto() const { return NearlineProfilePhoto::imageUrl(draftPhoto_); }

    Q_INVOKABLE void beginProfileEdit() { setDraftPhoto(savedPhoto_); }
    Q_INVOKABLE bool chooseProfilePhoto(const QUrl &url) {
        const auto png = NearlineProfilePhoto::prepare(url);
        if (png.isEmpty()) return false;
        setDraftPhoto(png);
        return true;
    }
    Q_INVOKABLE void removeProfilePhoto() { setDraftPhoto({}); }
    Q_INVOKABLE bool saveProfilePhoto() { return saveProfile(profilePhotoShared_); }
    Q_INVOKABLE bool saveProfile(bool sharePhoto) {
        const bool changed = draftPhoto_ != savedPhoto_;
        if (changed && !NearlineProfilePhoto::save(draftPhoto_)) return false;
        savedPhoto_ = draftPhoto_;
        // Publish only after both values are consistent. An opted-out photo
        // replacement must never be published between the two changes.
        setProfilePhotoShared(sharePhoto);
        if (changed) emit profilePhotoChanged();
        return true;
    }

signals:
    void notifyHostOnlineChanged();
    void profilePhotoChanged();
    void draftProfilePhotoChanged();
    void sendOnEnterChanged();
    void reduceMotionChanged();
    void themeModeChanged();
    void paletteNameChanged();
    void chatFontSizeChanged();
    void showMessageTimeChanged();
    void compactMessagesChanged();
    void profilePhotoSharedChanged();

private:
    void setDraftPhoto(const QByteArray &photo) {
        if (draftPhoto_ == photo) return;
        draftPhoto_ = photo;
        emit draftProfilePhotoChanged();
    }

    QByteArray savedPhoto_;
    QByteArray draftPhoto_;
    static bool validTheme(const QString &theme) {
        return theme == QStringLiteral("light") || theme == QStringLiteral("dark")
            || theme == QStringLiteral("hacker");
    }
    static bool validPalette(const QString &palette) {
        return palette == QStringLiteral("aurora") || palette == QStringLiteral("ember")
            || palette == QStringLiteral("iris");
    }

    QSettings settings_;
    bool sendOnEnter_ = true;
    bool reduceMotion_ = false;
    int chatFontSize_ = 15;
    bool showMessageTime_ = true;
    bool compactMessages_ = false;
    bool profilePhotoShared_ = false;
    QString mode_ = QStringLiteral("dark");
    QString palette_ = QStringLiteral("aurora");
};
