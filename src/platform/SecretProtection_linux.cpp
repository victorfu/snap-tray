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
} // namespace

// The key is binary; the Secret Service password API stores text, so it is
// kept base64-encoded.
Sync::KeyVault::Status loadPlatformKey(const QString& account, QByteArray* key)
{
    const QByteArray application = account.toUtf8();
    GError* error = nullptr;
    gchar* secret = secret_password_lookup_sync(schema(), nullptr, &error, kAttrApplication,
                                                application.constData(), kAttrPurpose, kPurpose, nullptr);
    if (error) {
        // No keyring daemon, D-Bus unavailable, or unlocking was refused.
        logFailure("read", error);
        g_error_free(error);
        return Sync::KeyVault::Status::Unavailable;
    }
    if (!secret) {
        return Sync::KeyVault::Status::NotFound;
    }
    *key = QByteArray::fromBase64(QByteArray(secret));
    secret_password_free(secret);
    return Sync::KeyVault::Status::Ok;
}

Sync::KeyVault::Status storePlatformKey(const QString& account, const QByteArray& key)
{
    const QByteArray application = account.toUtf8();
    const QByteArray label = QStringLiteral("SnapTray Device Sync (%1)").arg(account).toUtf8();
    QByteArray encoded = key.toBase64();
    GError* error = nullptr;
    const gboolean stored = secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, label.constData(),
                                                       encoded.constData(), nullptr, &error, kAttrApplication,
                                                       application.constData(), kAttrPurpose, kPurpose, nullptr);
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
    const QByteArray application = account.toUtf8();
    GError* error = nullptr;
    secret_password_clear_sync(schema(), nullptr, &error, kAttrApplication, application.constData(), kAttrPurpose,
                               kPurpose, nullptr);
    if (error) {
        g_error_free(error);
        return false;
    }
    return true;
}

} // namespace SnapTray
