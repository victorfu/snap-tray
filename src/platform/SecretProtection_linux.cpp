// glib names a struct member "signals", which Qt defines as a macro: include
// libsecret before any Qt header.
#include <libsecret/secret.h>

#include "platform/SecretProtection.h"

#include <QByteArray>
#include <QDebug>
#include <QString>

namespace SnapTray {

namespace {
constexpr const char* kAttrApplication = "application";
constexpr const char* kAttrPurpose = "purpose";
constexpr const char* kPurpose = "device-sync-file-key";

const SecretSchema* schema()
{
    static const SecretSchema kSchema = {
        "app.snaptray.DeviceSync",
        SECRET_SCHEMA_NONE,
        {
            {kAttrApplication, SECRET_SCHEMA_ATTRIBUTE_STRING},
            {kAttrPurpose, SECRET_SCHEMA_ATTRIBUTE_STRING},
            {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING},
        },
        0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    };
    return &kSchema;
}

void logFailure(const char* what, GError* error)
{
    qWarning() << "DeviceSync: Secret Service" << what << "failed:"
               << (error && error->message ? QString::fromUtf8(error->message) : QString());
}

// Use the same Secret Service for search, lookup, store and clear. The
// password API can select a separate file backend when a launcher (e.g.
// tmux installed via snap) passes SNAP_NAME to a native desktop process.
GHashTable* keyAttributes(const QString& account)
{
    return secret_attributes_build(schema(), kAttrApplication, account.toUtf8().constData(),
                                   kAttrPurpose, kPurpose, nullptr);
}

enum class ItemPresence { Absent, Present, Unknown };

// Whether the key item exists at all, readable or not. A lookup alone cannot
// tell: it returns nothing, without an error, both when there is no item and
// when the item sits in a collection that stayed locked (the unlock prompt
// was dismissed). This search neither unlocks nor reads secrets, so it shows
// locked items too and never prompts.
ItemPresence findItem(GHashTable* attributes)
{
    GError* error = nullptr;
    GList* items = secret_service_search_sync(nullptr, schema(), attributes, SECRET_SEARCH_ALL, nullptr, &error);
    if (error) {
        logFailure("search", error);
        g_error_free(error);
        return ItemPresence::Unknown;
    }
    const bool present = items != nullptr;
    g_list_free_full(items, g_object_unref);
    return present ? ItemPresence::Present : ItemPresence::Absent;
}
} // namespace

// Keep the original base64 text format for existing keyring entries.
Sync::KeyVault::Status loadPlatformKey(const QString& account, QByteArray* key)
{
    g_autoptr(GHashTable) attributes = keyAttributes(account);
    GError* error = nullptr;
    g_autoptr(SecretValue) secret = secret_service_lookup_sync(nullptr, schema(), attributes, nullptr, &error);
    if (error) {
        // No keyring daemon, D-Bus unavailable, or unlocking was refused.
        logFailure("read", error);
        g_error_free(error);
        return Sync::KeyVault::Status::Unavailable;
    }
    if (!secret) {
        // Only "no such item" may read as NotFound: the files this key
        // protects are given up when it is gone, and a new key replaces it.
        if (findItem(attributes) != ItemPresence::Absent) {
            qWarning() << "DeviceSync: the key in the Secret Service is locked";
            return Sync::KeyVault::Status::Unavailable;
        }
        // Older builds may have stored the only copy in libsecret's portal
        // backend. Check it only after ruling out a locked service item.
        secret = secret_password_lookupv_binary_sync(schema(), attributes, nullptr, &error);
        if (error) {
            logFailure("legacy read", error);
            g_error_free(error);
            return Sync::KeyVault::Status::Unavailable;
        }
        if (!secret) {
            return Sync::KeyVault::Status::NotFound;
        }
    }
    *key = QByteArray::fromBase64(QByteArray(secret_value_get_text(secret)));
    return Sync::KeyVault::Status::Ok;
}

Sync::KeyVault::Status storePlatformKey(const QString& account, const QByteArray& key)
{
    g_autoptr(GHashTable) attributes = keyAttributes(account);
    const QByteArray label = QStringLiteral("SnapTray Device Sync (%1)").arg(account).toUtf8();
    // Storing replaces an item with the same attributes. Never replace one:
    // it may be the key of files already saved (stored by another instance,
    // or locked just now). The caller reads back whichever key is kept.
    switch (findItem(attributes)) {
    case ItemPresence::Present:
        return Sync::KeyVault::Status::Ok;
    case ItemPresence::Unknown:
        return Sync::KeyVault::Status::Unavailable;
    case ItemPresence::Absent:
        break;
    }
    QByteArray encoded = key.toBase64();
    GError* error = nullptr;
    g_autoptr(SecretValue) value = secret_value_new(encoded.constData(), encoded.size(), "text/plain");
    const gboolean stored = secret_service_store_sync(nullptr, schema(), attributes, SECRET_COLLECTION_DEFAULT,
                                                       label.constData(), value, nullptr, &error);
    encoded.fill('\0');
    if (error || !stored) {
        logFailure("write", error);
        if (error) {
            g_error_free(error);
        }
        return Sync::KeyVault::Status::Unavailable;
    }
    return Sync::KeyVault::Status::Ok;
}

bool removePlatformKey(const QString& account)
{
    g_autoptr(GHashTable) attributes = keyAttributes(account);
    GError* error = nullptr;
    secret_service_clear_sync(nullptr, schema(), attributes, nullptr, &error);
    if (error) {
        g_error_free(error);
        return false;
    }
    return true;
}

} // namespace SnapTray
