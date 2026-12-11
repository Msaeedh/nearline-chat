#pragma once

#include <QImage>
#include <QString>

namespace NearlinePresenter {

// Runs on a worker thread. The caller selected this local PDF explicitly;
// this renderer never fetches a network URL or accepts a path from a peer.
struct PdfPreview {
    int pages = 0;
    QImage image;
    QString error;
};
bool nativePdfAvailable();
PdfPreview renderPdf(const QString &path, int page, int width = 1200, int height = 900);
}
