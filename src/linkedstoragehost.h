#pragma once
#include <QJsonObject>
#include <QString>
#include <memory>

class LinkedStorageHost final {
public:
    static constexpr int Chunk = 20 * 1024;
    static constexpr qint64 FileLimit = 64ll * 1024 * 1024;
    LinkedStorageHost();
    ~LinkedStorageHost();
    bool begin(qint64 androidSession = 0);
    QJsonObject command(const QJsonObject &request);
    void stop();
private:
    struct State;
    std::unique_ptr<State> d;
};
