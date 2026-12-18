#pragma once

#include "sync/SyncStore.h"

namespace SnapTray {

// Protects device-sync secrets at rest with what the platform offers:
// DPAPI (current user) on Windows; on macOS a file key in the login Keychain;
// on Linux a file key in the Secret Service (GNOME Keyring, KWallet) when
// built with libsecret. Without any of these, files rely on the owner-only
// permissions SyncStore sets.
Sync::SecretCodec platformSecretCodec();

#if defined(Q_OS_MACOS) || defined(SNAPTRAY_HAVE_LIBSECRET)
// The device-sync file key for this account, in the platform key vault.
Sync::KeyVault::Status loadPlatformKey(const QString& account, QByteArray* key);
Sync::KeyVault::Status storePlatformKey(const QString& account, const QByteArray& key);
// Delete the key (tests and resets). True if it is gone afterwards.
bool removePlatformKey(const QString& account);
#endif

} // namespace SnapTray
