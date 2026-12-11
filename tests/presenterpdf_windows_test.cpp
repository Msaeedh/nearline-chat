#include "presenterpdf.h"

#include <QFile>
#include <QGuiApplication>
#include <QPainter>
#include <QPdfWriter>
#include <QTemporaryDir>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    using namespace NearlinePresenter;
    if (!nativePdfAvailable()) return 1;
    QTemporaryDir dir;
    if (!dir.isValid()) return 2;
    const auto path = dir.filePath(QStringLiteral("presenter-fixture.pdf"));
    {
        QPdfWriter pdf(path);
        QPainter painter(&pdf);
        if (!painter.isActive()) return 3;
        painter.fillRect(QRect(100, 100, 4000, 4000), Qt::red);
        if (!pdf.newPage()) return 4;
        painter.fillRect(QRect(100, 100, 4000, 4000), Qt::blue);
    }
    const auto a = renderPdf(path, 0), b = renderPdf(path, 1);
    if (!a.error.isEmpty() || !b.error.isEmpty() || a.pages != 2 || b.pages != 2
        || a.image.isNull() || b.image.isNull() || a.image == b.image) return 5;
    if (renderPdf(path, 2).error.isEmpty() || renderPdf(dir.filePath("missing.pdf"), 0).error.isEmpty()) return 6;
    QFile bad(dir.filePath("invalid.pdf"));
    if (!bad.open(QIODevice::WriteOnly) || bad.write("not a pdf") != 9) return 7;
    bad.close();
    if (renderPdf(bad.fileName(), 0).error.isEmpty()) return 8;
}
