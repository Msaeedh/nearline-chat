#include "playbackjitter.h"
#include <QByteArray>
#include <cstdio>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Playback jitter test failed at line %d\n", __LINE__); return 1; } } while (false)

int main() {
    Nearline::PlaybackJitter buffer;
    buffer.reset(48000, 2);
    const auto packet = buffer.bytesForMs(15);
    const auto free = buffer.bytesForMs(125);
    CHECK(buffer.append(QByteArray(packet, 'a'), 0));
    CHECK(buffer.budget(free, 0, true, 0) == 0);
    CHECK(buffer.append(QByteArray(packet, 'b'), 10));
    CHECK(buffer.budget(free, 0, true, 10) == 0);
    CHECK(buffer.append(QByteArray(packet, 'c'), 20));
    CHECK(buffer.budget(free, 0, true, 20) == 3 * packet);
    // A busy or short-writing sink does not discard the remainder.
    CHECK(buffer.budget(0, free, false, 20) == 0 && buffer.size() == 3 * packet);
    buffer.consume(packet + 2);
    CHECK(buffer.size() == 2 * packet - 2 && buffer.data()[0] == 'b');
    CHECK(buffer.budget(free, buffer.bytesForMs(55), false, 20) == 0);
    buffer.consume(buffer.size());
    CHECK(buffer.size() == 0);
    // A real starvation re-arms buffering, including after an idle period.
    CHECK(buffer.append(QByteArray(packet, 'd'), 100));
    CHECK(buffer.budget(free, 0, true, 110) == 0);
    CHECK(buffer.budget(free, 0, true, 165) == packet);
    buffer.consume(packet);
    // A burst retains recent samples without growing the live latency.
    for (int i = 0; i < 10; ++i)
        CHECK(buffer.append(QByteArray(packet, char('0' + i)), 200));
    CHECK(buffer.size() <= buffer.bytesForMs(130) && buffer.data()[0] != '0');
    CHECK(buffer.data()[buffer.size() - 1] == '9');
    CHECK(buffer.budget(free, 0, true, 200) == buffer.bytesForMs(55));
    // Keep a partial frame already started in the audio device.
    buffer.reset(48000, 2);
    CHECK(buffer.append(QByteArray(packet, 'x'), 0));
    buffer.consume(1);
    for (int i = 0; i < 10; ++i) CHECK(buffer.append(QByteArray(packet, 'y'), 0));
    CHECK(buffer.size() <= buffer.bytesForMs(130) && buffer.data()[0] == 'x');
    CHECK(buffer.data()[3] == 'y');
    buffer.reset(48000, 1);
    CHECK(buffer.size() == 0 && buffer.bytesForMs(45) == 4320);
    CHECK(!buffer.append(QByteArray(3, 'a'), 0));
}
