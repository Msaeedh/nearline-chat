#include "incomingsharecache.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QUuid>

#include <cstdio>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QTemporaryDir temporary;
    if (!temporary.isValid()) return 1;
    const auto root = temporary.path() + "/incoming-share";
    const auto validId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto holder = root + "/" + validId;
    const auto other = temporary.path() + "/" + validId;
    const auto child = holder + "/" + validId;
    if (!QDir().mkpath(holder) || !QDir().mkpath(other) || !QDir().mkpath(child)
        || !QDir().mkpath(root + "/not-a-uuid")) return 2;

    const auto real = holder + "/test.zip";
    const auto sibling = other + "/test.zip";
    const auto nested = child + "/test.zip";
    const auto loose = root + "/test.zip";
    const auto badHolder = root + "/not-a-uuid/test.zip";
    for (const auto &name : {real, sibling, nested, loose, badHolder}) {
        QFile file(name);
        if (!file.open(QIODevice::WriteOnly) || file.write("archive", 7) != 7) return 3;
    }
    const auto canonicalRoot = QFileInfo(root).canonicalFilePath();
    const auto contains = [&canonicalRoot](const QString &file) {
        return NearlineIncomingShareCache::contains(canonicalRoot, QFileInfo(file));
    };
    if (!contains(real) || contains(sibling) || contains(nested) || contains(loose)
        || contains(badHolder) || contains(holder) || contains(holder + "/missing.zip")) {
        std::fputs("Incoming-share cache did not enforce the Java staging layout.\n", stderr);
        return 4;
    }
#ifndef Q_OS_WIN
    const auto linkedFile = holder + "/linked.zip";
    const auto linkedHolder = root + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!QFile::link(sibling, linkedFile) || !QFile::link(other, linkedHolder)) return 5;
    if (contains(linkedFile) || contains(linkedHolder + "/test.zip")) return 6;
#endif
    return 0;
}
