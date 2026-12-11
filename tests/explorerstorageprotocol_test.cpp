#include "explorerstorageprotocol.h"
#include <QTextStream>

int main() {
    using namespace nearline::explorer;
    using Kind = Request::Kind;
    int failures = 0;
    auto expect = [&](bool pass, const char *description) {
        if (!pass) { QTextStream(stderr) << description << '\n'; ++failures; }
    };
    expect(decode({{"action", "explorer-stat"}, {"path", ""}}).kind == Kind::Stat, "virtual root");
    expect(decode({{"action", "explorer-stat"}, {"path", QString::fromUtf8("0/اسناد/File.txt")}})
               .kind == Kind::Stat, "Unicode nested file");
    auto list = decode({{"action", "explorer-list"}, {"path", "0/DCIM"}, {"offset", 48}});
    expect(list.kind == Kind::List && list.offset == 48, "paged list");
    auto read = decode({{"action", "explorer-read"}, {"path", "0/DCIM/clip.mp4"},
                        {"offset", double(1ll << 35)}, {"count", ReadSize}});
    expect(read.kind == Kind::Read && read.offset == (1ll << 35) && read.count == ReadSize,
           "random read beyond 32-bit offset");
    const QStringList invalidPaths{"/0/DCIM", "0/", "0//DCIM", ".", "..", "0/../DCIM",
        "0/DCIM/..", "0/filename.", "0/file:stream", "0/\\folder", "0/ padded",
        QStringLiteral("0/file") + QChar(0), QStringLiteral("0/file") + QChar(0x7f),
        QString("x/").repeated(MaxDepth) + "leaf", "0/" + QString(181, u'x')};
    for (const auto &path : invalidPaths)
        expect(decode({{"action", "explorer-stat"}, {"path", path}}).kind == Kind::Invalid, "unsafe path");
    for (const auto count : {0, -1, ReadSize + 1})
        expect(decode({{"action", "explorer-read"}, {"path", "0/video"}, {"offset", 0}, {"count", count}})
                   .kind == Kind::Invalid, "invalid count");
    expect(decode({{"action", "explorer-list"}, {"path", ""}, {"offset", 1.5}}).kind == Kind::Invalid,
           "fractional offset");
    expect(decode({{"action", "explorer-list"}, {"path", ""}, {"offset", MaxPageOffset + 1}})
               .kind == Kind::Invalid, "page limit");
    expect(decode({{"action", "explorer-write"}, {"path", "0/video"}}).kind == Kind::Invalid,
           "mutation not accidentally enabled");
    expect(decode({{"action", "explorer-stat"}, {"path", "0"}, {"offset", 0}}).kind == Kind::Invalid,
           "unexpected keys");
    return failures ? 1 : 0;
}
