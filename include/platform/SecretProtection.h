#pragma once

#include "sync/SyncStore.h"

namespace SnapTray {

// Protects device-sync secrets at rest with what the platform offers:
// DPAPI (current user) on Windows. Elsewhere the secret is stored as is and
// relies on the owner-only permissions SyncStore sets on its files.
Sync::SecretCodec platformSecretCodec();

} // namespace SnapTray
