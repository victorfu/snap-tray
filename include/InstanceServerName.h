#pragma once

#include <QCryptographicHash>
#include <QString>
#ifdef Q_OS_LINUX
#include <unistd.h>
#endif

namespace SnapTray {

inline QString instanceServerName(const QString& appId)
{
    QByteArray key = appId.toUtf8();
#ifdef Q_OS_LINUX
    // Different desktop users can share both /tmp and the socket namespace.
    key += ':' + QByteArray::number(geteuid());
#endif
    return QStringLiteral("snaptray-")
        + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Md5).toHex());
}

} // namespace SnapTray
