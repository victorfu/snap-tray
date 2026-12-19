#include "platform/SecretProtection.h"

#include <QCoreApplication>
#include <QDebug>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dpapi.h>
#endif

namespace SnapTray {

#ifdef Q_OS_WIN
namespace {
const wchar_t kDescription[] = L"SnapTray device sync";

QByteArray takeBlob(DATA_BLOB& blob)
{
    QByteArray data(reinterpret_cast<const char*>(blob.pbData), int(blob.cbData));
    SecureZeroMemory(blob.pbData, blob.cbData);
    LocalFree(blob.pbData);
    return data;
}
} // namespace

Sync::SecretCodec platformSecretCodec()
{
    Sync::SecretCodec codec;
    codec.protect = [](const QByteArray& plain) -> QByteArray {
        DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.constData()))};
        DATA_BLOB out{};
        if (!CryptProtectData(&in, kDescription, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            qWarning() << "DeviceSync: CryptProtectData failed, error" << GetLastError();
            return {};
        }
        return takeBlob(out);
    };
    codec.unprotect = [](const QByteArray& sealed) -> Sync::Unprotected {
        DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE*>(const_cast<char*>(sealed.constData()))};
        DATA_BLOB out{};
        if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            // Another user or machine: the data cannot be recovered here. The
            // caller sets the file aside rather than deleting it.
            qWarning() << "DeviceSync: CryptUnprotectData failed, error" << GetLastError();
            return {std::nullopt, false, false};
        }
        return {takeBlob(out), false, false};
    };
    return codec;
}
#elif defined(Q_OS_MACOS)
Sync::SecretCodec platformSecretCodec()
{
    return Sync::SecretCodec::ownerOnly();
}
#elif defined(SNAPTRAY_HAVE_LIBSECRET)
Sync::SecretCodec platformSecretCodec()
{
    // Debug and release builds keep separate keys, as they keep separate data.
    const QString account = QCoreApplication::applicationName();
    Sync::KeyVault vault;
    vault.load = [account](QByteArray* key) { return loadPlatformKey(account, key); };
    vault.store = [account](const QByteArray& key) { return storePlatformKey(account, key); };
    return Sync::SecretCodec::vaulted(std::move(vault));
}
#else
Sync::SecretCodec platformSecretCodec()
{
    // Built without libsecret: file permissions only.
    return Sync::SecretCodec::plain();
}
#endif

#ifndef Q_OS_MACOS
Sync::KeyVault legacyDeviceSyncVault()
{
    return {};
}
#endif

} // namespace SnapTray
