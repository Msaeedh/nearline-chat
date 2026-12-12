#pragma once

#include <QObject>
#include <QPointer>

class QWindow;

class NearlineWindowsCaption final : public QObject {
    Q_OBJECT
public:
    explicit NearlineWindowsCaption(QWindow *window);
    bool eventFilter(QObject *watched, QEvent *event) override;
public slots:
    void scheduleRefresh();
private:
    void refresh();
    QPointer<QWindow> window_;
    bool queued_ = false;
};
