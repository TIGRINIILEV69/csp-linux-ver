#pragma once

#include "common.h"

#include <QLocalServer>

namespace bridge {

/// Only launcher navigation goes over the socket. Material links can contain
/// login tokens and keep their own confirmation dialogue.
class Instance : public QObject {
    Q_OBJECT
public:
    /// Returns true if another launcher accepted the request.
    bool forward(const QString &action, const QString &version);

signals:
    void activate(bool assets, const QString &version);

private:
    FileLock lock;
    QLocalServer server;
};

} // namespace bridge
