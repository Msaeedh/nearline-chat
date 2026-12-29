#pragma once

#include <QByteArray>
#include <algorithm>

namespace Nearline {

// Small, bounded FIFO for live PCM16 playback. The audio device has its own
// queue; cap that queue too, so increasing device buffers do not add latency.
class PlaybackJitter {
public:
    void reset(int rate = 0, int channels = 0, int prebufferMs = 45,
               int queueMs = 130, int hardwareMs = 55) {
        prebufferMs_ = prebufferMs;
        queueMs_ = queueMs;
        hardwareMs_ = hardwareMs;
        rate_ = rate;
        frame_ = 2 * channels;
        pending_.clear();
        headPhase_ = 0;
        waitingSince_ = -1;
        primed_ = false;
    }

    bool append(const QByteArray &pcm, qint64 nowMs) {
        if (!frame_ || pcm.isEmpty() || pcm.size() > 16384 || pcm.size() % frame_) return false;
        if (pending_.isEmpty()) waitingSince_ = nowMs;
        pending_.append(pcm);
        const auto excess = pending_.size() - bytesForMs(queueMs_);
        if (excess > 0) {
            // Recover from bursts by dropping old complete frames. If the
            // device took a partial frame, preserve its remaining bytes.
            const auto carry = headPhase_ ? frame_ - headPhase_ : 0;
            const auto drop = ((excess + frame_ - 1) / frame_) * frame_;
            pending_.remove(carry, drop);
        }
        return true;
    }

    qsizetype budget(qsizetype free, qsizetype hardwareQueued, bool sinkIdle, qint64 nowMs) {
        if (pending_.isEmpty() || free <= 0) return 0;
        if (sinkIdle && hardwareQueued == 0) primed_ = false;
        if (!primed_) {
            // A short final packet must still be played if the source falls
            // silent before we collect the full prebuffer.
            if (pending_.size() < bytesForMs(prebufferMs_) && nowMs - waitingSince_ < prebufferMs_ + 20) return 0;
            primed_ = true;
        }
        const auto room = bytesForMs(hardwareMs_) - hardwareQueued;
        return std::max<qsizetype>(0, std::min({free, room, pending_.size()}));
    }

    const char *data() const { return pending_.constData(); }
    qsizetype size() const { return pending_.size(); }
    qsizetype bytesForMs(int ms) const { return qsizetype(rate_) * ms / 1000 * frame_; }

    void consume(qsizetype count) {
        if (!frame_ || count <= 0) return;
        count = std::min(count, pending_.size());
        headPhase_ = (headPhase_ + count) % frame_;
        pending_.remove(0, count);
        if (pending_.isEmpty()) waitingSince_ = -1;
    }

private:
    QByteArray pending_;
    int rate_ = 0, frame_ = 0, headPhase_ = 0;
    int prebufferMs_ = 45, queueMs_ = 130, hardwareMs_ = 55;
    qint64 waitingSince_ = -1;
    bool primed_ = false;
};

} // namespace Nearline
