#pragma once

#include "profilephoto.h"
#include "chatwallpaper.h"

#include <QObject>
#include <QtMinMax>
#include <QSettings>
#include <QString>

class Preferences final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool notifyHostOnline READ notifyHostOnline WRITE setNotifyHostOnline NOTIFY notifyHostOnlineChanged FINAL)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged FINAL)
    Q_PROPERTY(QUrl chatWallpaper READ chatWallpaper NOTIFY chatWallpaperChanged FINAL)
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged FINAL)
    Q_PROPERTY(QString paletteName READ paletteName WRITE setPaletteName NOTIFY paletteNameChanged FINAL)
    Q_PROPERTY(bool sendOnEnter READ sendOnEnter WRITE setSendOnEnter NOTIFY sendOnEnterChanged FINAL)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY reduceMotionChanged FINAL)
    Q_PROPERTY(QUrl profilePhoto READ profilePhoto NOTIFY profilePhotoChanged FINAL)
    Q_PROPERTY(QUrl draftProfilePhoto READ draftProfilePhoto NOTIFY draftProfilePhotoChanged FINAL)
    Q_PROPERTY(bool showMessageTime READ showMessageTime WRITE setShowMessageTime NOTIFY showMessageTimeChanged FINAL)
    Q_PROPERTY(bool compactMessages READ compactMessages WRITE setCompactMessages NOTIFY compactMessagesChanged FINAL)
    Q_PROPERTY(int chatFontSize READ chatFontSize WRITE setChatFontSize NOTIFY chatFontSizeChanged FINAL)
    Q_PROPERTY(bool profilePhotoShared READ profilePhotoShared NOTIFY profilePhotoSharedChanged FINAL)
    Q_PROPERTY(QStringList conversationPins READ conversationPins WRITE setConversationPins NOTIFY conversationPinsChanged FINAL)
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
        if (settings_.value(QStringLiteral("appearance/language")).toString() == QStringLiteral("fa"))
            language_ = QStringLiteral("fa");
    }

    QStringList conversationPins() const { return settings_.value(QStringLiteral("chat/pins")).toStringList(); }
    void setConversationPins(QStringList pins) {
        pins.removeDuplicates();
        pins = pins.mid(0, 192);
        if (conversationPins() == pins) return;
        settings_.setValue(QStringLiteral("chat/pins"), pins);
        emit conversationPinsChanged();
    }

    bool notifyHostOnline() const { return settings_.value(QStringLiteral("alerts/notifyHostOnline"), true).toBool(); }
    void setNotifyHostOnline(bool enabled) {
        if (notifyHostOnline() == enabled) return;
        settings_.setValue(QStringLiteral("alerts/notifyHostOnline"), enabled);
        emit notifyHostOnlineChanged();
    }

    QString language() const { return language_; }
    void setLanguage(const QString &language) {
        if ((language != QStringLiteral("en") && language != QStringLiteral("fa")) || language == language_) return;
        language_ = language;
        settings_.setValue(QStringLiteral("appearance/language"), language_);
        emit languageChanged();
    }

    QUrl chatWallpaper() const {
        const auto path = NearlineChatWallpaper::savedPath(mode_);
        if (path.isEmpty() || !QFile::exists(path)) return {};
        auto url = QUrl::fromLocalFile(path);
        // Force QML to reload if another image replaces the current theme's.
        url.setQuery(QString::number(wallpaperRevision_));
        return url;
    }

    Q_INVOKABLE bool chooseChatWallpaper(const QUrl &url) {
        if (!NearlineChatWallpaper::importImage(url, NearlineChatWallpaper::savedPath(mode_))) return false;
        ++wallpaperRevision_;
        emit chatWallpaperChanged();
        return true;
    }

    Q_INVOKABLE bool resetChatWallpaper() {
        const auto path = NearlineChatWallpaper::savedPath(mode_);
        if (!path.isEmpty() && QFile::exists(path) && !QFile::remove(path)) return false;
        ++wallpaperRevision_;
        emit chatWallpaperChanged();
        return true;
    }

    QString themeMode() const { return mode_; }
    QString paletteName() const { return palette_; }

    void setThemeMode(const QString &mode) {
        if (!validTheme(mode) || mode == mode_) return;
        mode_ = mode;
        settings_.setValue(QStringLiteral("appearance/theme"), mode_);
        emit themeModeChanged();
        emit chatWallpaperChanged();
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
    Q_INVOKABLE bool saveProfilePhoto() {
        const bool changed = draftPhoto_ != savedPhoto_;
        if (changed && !NearlineProfilePhoto::save(draftPhoto_)) return false;
        savedPhoto_ = draftPhoto_;
        // A Save after the visibility notice publishes a selected photo by default.
        // Retaining the previously saved flag ensures legacy private photos don't
        // become public just because the user installed an update.
        const bool shared = !savedPhoto_.isEmpty();
        if (profilePhotoShared_ != shared) {
            profilePhotoShared_ = shared;
            settings_.setValue(QStringLiteral("profile/sharePhoto"), shared);
            emit profilePhotoSharedChanged();
        }
        if (changed) emit profilePhotoChanged();
        return true;
    }

signals:
    void conversationPinsChanged();
    void languageChanged();
    void chatWallpaperChanged();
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
    uint wallpaperRevision_ = 0;
    QString language_ = QStringLiteral("en");
    QString mode_ = QStringLiteral("dark");
    QString palette_ = QStringLiteral("aurora");
};
