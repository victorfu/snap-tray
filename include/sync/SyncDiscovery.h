#pragma once

#include "sync/SyncProtocol.h"

#include <QHostAddress>
#include <QList>
#include <QNetworkInterface>
#include <QObject>

class QUdpSocket;

namespace SnapTray::Sync {

// UDP side of device sync: link-local multicast announcements plus unicast
// probes for networks that drop multicast (a subnet scan, replies to probes,
// and a manually entered address). Dialing a device's last-known address is
// SyncService's job, over TCP.
class SyncDiscovery : public QObject
{
    Q_OBJECT

public:
    SyncDiscovery(QHostAddress group, quint16 bindPort, QList<quint16> announcePorts,
                  QObject* parent = nullptr);
    ~SyncDiscovery() override;

    bool start();
    void stop();
    bool isRunning() const { return m_socket != nullptr; }
    // Bound, joined the multicast group, and the last announcement was not
    // refused by the OS (as when macOS Local Network access is denied).
    bool isHealthy() const
    {
        return m_socket && !m_interfaces.isEmpty() && m_multicastJoined && !m_lastBroadcastFailed;
    }
    quint16 boundPort() const;
    QList<quint16> announcePorts() const { return m_announcePorts; }

    void broadcast(const QByteArray& datagram);
    void sendTo(const QByteArray& datagram, const QHostAddress& address, quint16 port);
    // Unicast the datagram to every host of each local IPv4 subnet, capped so a
    // large corporate subnet is not flooded.
    int scanSubnets(const QByteArray& datagram);

    // Hosts of an IPv4 network, excluding the network/broadcast addresses and
    // our own address; larger networks are narrowed to our own /24.
    static QList<QHostAddress> subnetHosts(const QNetworkAddressEntry& entry);

    static constexpr int kMaxScanHosts = 254;

signals:
    void datagramReceived(const SnapTray::Sync::Datagram& datagram, const QHostAddress& from,
                          quint16 fromPort);
    // isHealthy() changed after an announcement (e.g. the user allowed or
    // denied Local Network access).
    void healthChanged(bool healthy);

private:
    void onReadyRead();
    void joinGroups(const QList<QNetworkInterface>& interfaces);
    QList<QNetworkInterface> m_interfaces;
    bool m_defaultRoute = false;

    QHostAddress m_group;
    quint16 m_bindPort;
    QList<quint16> m_announcePorts;
    QUdpSocket* m_socket = nullptr;
    bool m_multicastJoined = false;
    bool m_lastBroadcastFailed = false;
};

} // namespace SnapTray::Sync
