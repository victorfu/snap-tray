#pragma once

#include "sync/SyncStore.h"

namespace SnapTray {

// Windows uses DPAPI, macOS uses owner-only files and Linux uses
// Secret Service when built with libsecret.
Sync::SecretCodec platformSecretCodec();

// Only available for importing older macOS pairings. Obtaining the reader
// does not access the Keychain. Calling its load function can prompt.
Sync::KeyVault legacyDeviceSyncVault();

#if defined(SNAPTRAY_HAVE_LIBSECRET)
// The device-sync file key for this account, in the platform key vault.
Sync::KeyVault::Status loadPlatformKey(const QString& account, QByteArray* key);
Sync::KeyVault::Status storePlatformKey(const QString& account, const QByteArray& key);
// Delete the key (tests only). True if it is gone afterwards.
bool removePlatformKey(const QString& account);
#endif

} // namespace SnapTray
