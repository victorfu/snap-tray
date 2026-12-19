#include "sync/SyncDiscovery.h"

#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QUdpSocket>
#include <algorithm>

namespace SnapTray::Sync {

namespace {
constexpr int kPreferredPrefix = 24;

bool usableInterface(const QNetworkInterface& iface)
{
    const auto flags = iface.flags();
    return flags.testFlag(QNetworkInterface::IsUp) && flags.testFlag(QNetworkInterface::IsRunning)
        && flags.testFlag(QNetworkInterface::CanMulticast) && !flags.testFlag(QNetworkInterface::IsLoopBack);
}

QList<QNetworkInterface> multicastInterfaces()
{
    QList<QNetworkInterface> result;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        if (!usableInterface(iface)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                result.append(iface);
                break;
            }
        }
    }
    return result;
}
} // namespace

SyncDiscovery::SyncDiscovery(QHostAddress group, quint16 bindPort, QList<quint16> announcePorts,
                             QObject* parent)
    : QObject(parent)
    , m_group(std::move(group))
    , m_bindPort(bindPort)
    , m_announcePorts(std::move(announcePorts))
{
}

SyncDiscovery::~SyncDiscovery()
{
    stop();
}

bool SyncDiscovery::start()
{
    if (m_socket) {
        return true;
    }
    m_socket = new QUdpSocket(this);
    if (!m_socket->bind(QHostAddress::AnyIPv4, m_bindPort,
                        QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        qWarning() << "DeviceSync: cannot bind UDP port" << m_bindPort << m_socket->errorString();
        delete m_socket;
        m_socket = nullptr;
        return false;
    }
    m_socket->setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
    m_socket->setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
    joinGroups(multicastInterfaces());
    connect(m_socket, &QUdpSocket::readyRead, this, &SyncDiscovery::onReadyRead);
    return true;
}

void SyncDiscovery::joinGroups(const QList<QNetworkInterface>& interfaces)
{
    m_interfaces = interfaces;
    m_defaultRoute = false;
    bool joined = false;
    for (const QNetworkInterface& iface : interfaces) {
        joined = m_socket->joinMulticastGroup(m_group, iface) || joined;
    }
    if (!joined) {
        // No usable interface (or the OS refused per interface): fall back to
        // the default route so loopback-only setups still work.
        joined = m_socket->joinMulticastGroup(m_group);
        m_defaultRoute = joined;
        if (!joined) {
            qWarning() << "DeviceSync: cannot join multicast group" << m_group.toString()
                       << m_socket->errorString();
        }
    }
    m_multicastJoined = joined;
}

void SyncDiscovery::stop()
{
    if (!m_socket) {
        return;
    }
    m_socket->disconnect(this);
    m_socket->close();
    delete m_socket;
    m_socket = nullptr;
    m_multicastJoined = false;
    m_lastBroadcastFailed = false;
}

quint16 SyncDiscovery::boundPort() const
{
    return m_socket ? m_socket->localPort() : 0;
}

void SyncDiscovery::broadcast(const QByteArray& datagram)
{
    if (!m_socket) {
        return;
    }
    const QList<QNetworkInterface> interfaces = multicastInterfaces();
    const bool wasHealthy = isHealthy();
    // Rejoin after permission changes or a new IPv4 interface, keeping TCP sessions alive.
    const bool changed = interfaces.size() != m_interfaces.size()
        || !std::equal(interfaces.cbegin(), interfaces.cend(), m_interfaces.cbegin(),
                       [](const QNetworkInterface& a, const QNetworkInterface& b) {
                           return a.index() == b.index() && a.addressEntries() == b.addressEntries();
                       });
    if (changed || !m_multicastJoined || m_lastBroadcastFailed) {
        if (m_defaultRoute) {
            m_socket->leaveMulticastGroup(m_group);
        } else if (m_multicastJoined) {
            for (const auto& iface : m_interfaces) {
                m_socket->leaveMulticastGroup(m_group, iface);
            }
        }
        joinGroups(interfaces);
    }
    bool anySent = false;
    for (quint16 port : m_announcePorts) {
        if (interfaces.isEmpty()) {
            anySent = m_socket->writeDatagram(datagram, m_group, port) >= 0 || anySent;
            continue;
        }
        for (const QNetworkInterface& iface : interfaces) {
            m_socket->setMulticastInterface(iface);
            anySent = m_socket->writeDatagram(datagram, m_group, port) >= 0 || anySent;
        }
    }
    if (!anySent && !m_lastBroadcastFailed) {
        qWarning() << "DeviceSync: the system refused discovery announcements" << m_socket->errorString();
    }
    m_lastBroadcastFailed = !anySent;
    if (isHealthy() != wasHealthy) {
        emit healthChanged(isHealthy());
    }
}

void SyncDiscovery::sendTo(const QByteArray& datagram, const QHostAddress& address, quint16 port)
{
    if (m_socket && !address.isNull() && port != 0) {
        m_socket->writeDatagram(datagram, address, port);
    }
}

QList<QHostAddress> SyncDiscovery::subnetHosts(const QNetworkAddressEntry& entry)
{
    QList<QHostAddress> hosts;
    const QHostAddress ip = entry.ip();
    if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLoopback() || ip.isLinkLocal()) {
        return hosts;
    }
    int prefix = entry.prefixLength();
    if (prefix < kPreferredPrefix) {
        prefix = kPreferredPrefix;
    }
    if (prefix >= 31) {
        return hosts;
    }
    const quint32 self = ip.toIPv4Address();
    const quint32 mask = prefix == 0 ? 0 : (~quint32(0) << (32 - prefix));
    const quint32 network = self & mask;
    const quint32 broadcast = network | ~mask;
    for (quint32 host = network + 1; host < broadcast && hosts.size() < kMaxScanHosts; ++host) {
        if (host != self) {
            hosts.append(QHostAddress(host));
        }
    }
    return hosts;
}

int SyncDiscovery::scanSubnets(const QByteArray& datagram)
{
    if (!m_socket) {
        return 0;
    }
    int sent = 0;
    for (const QNetworkInterface& iface : multicastInterfaces()) {
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            for (const QHostAddress& host : subnetHosts(entry)) {
                for (quint16 port : m_announcePorts) {
                    m_socket->writeDatagram(datagram, host, port);
                    ++sent;
                }
            }
        }
    }
    return sent;
}

void SyncDiscovery::onReadyRead()
{
    while (m_socket && m_socket->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_socket->receiveDatagram(kMaxDatagramSize + 1);
        if (!datagram.isValid()) {
            continue;
        }
        const auto parsed = Discovery::parse(datagram.data());
        if (!parsed) {
            continue;
        }
        QHostAddress sender = datagram.senderAddress();
        // Unmap IPv4-mapped IPv6 so addresses compare and display normally.
        bool isV4 = false;
        const quint32 v4 = sender.toIPv4Address(&isV4);
        if (isV4) {
            sender = QHostAddress(v4);
        }
        emit datagramReceived(*parsed, sender, quint16(datagram.senderPort()));
    }
}

} // namespace SnapTray::Sync
