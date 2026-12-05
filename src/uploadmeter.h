#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QVariantMap>

// Reports sender-side I/O, not delivery. Even 100% can be waiting for an ACK.
class UploadMeter {
public:
    bool begin(const QString &id, const QString &peer, const QString &kind, qint64 total) {
        const bool changed = id_ != id;
        if (changed) {
            id_ = id;
            peer_ = peer;
            kind_ = kind;
            total_ = total;
            last_ = -1;
            tick_.start();
        }
        return changed;
    }
    bool advance(qint64 bytes) {
        bytes = qBound(qint64(0), bytes, total_);
        if (last_ == bytes) return false;
        last_ = bytes;
        return true;
    }
    QVariantMap snapshot() const {
        if (id_.isEmpty() || total_ <= 0) return {};
        const auto sent = qMax(qint64(0), last_);
        const auto elapsed = tick_.elapsed();
        const int percent = static_cast<int>(100 * sent / total_);
        const int eta = sent == total_ ? 0 : elapsed < 400 || sent <= 0 ? -1
            : static_cast<int>(qBound(qint64(1), elapsed * (total_ - sent) / sent / 1000, qint64(86400)));
        return {{"id", id_}, {"peer", peer_}, {"kind", kind_}, {"percent", percent}, {"eta", eta}};
    }
    QString id() const { return id_; }
private:
    QString id_, peer_, kind_;
    qint64 total_ = 0, last_ = -1;
    QElapsedTimer tick_;
};
