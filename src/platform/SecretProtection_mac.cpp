#include "platform/SecretProtection.h"

#include <QDebug>

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace SnapTray {

namespace {
// The Keychain item: a generic password per application name.
constexpr const char* kService = "SnapTray Device Sync";

CFStringRef toCFString(const QString& text)
{
    return text.toCFString();
}

// A query that matches this account's item. The caller releases it.
CFMutableDictionaryRef itemQuery(const QString& account)
{
    CFMutableDictionaryRef query = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                             &kCFTypeDictionaryValueCallBacks);
    CFStringRef service = toCFString(QString::fromLatin1(kService));
    CFStringRef accountName = toCFString(account);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, service);
    CFDictionarySetValue(query, kSecAttrAccount, accountName);
    CFRelease(service);
    CFRelease(accountName);
    return query;
}

Sync::KeyVault::Status statusFor(OSStatus status)
{
    switch (status) {
    case errSecSuccess:
        return Sync::KeyVault::Status::Ok;
    case errSecItemNotFound:
        return Sync::KeyVault::Status::NotFound;
    default:
        // Locked, interaction not allowed, access refused or cancelled:
        // the key may exist, but we cannot use it now.
        return Sync::KeyVault::Status::Unavailable;
    }
}

void logFailure(const char* what, OSStatus status)
{
    CFStringRef message = SecCopyErrorMessageString(status, nullptr);
    qWarning() << "DeviceSync: Keychain" << what << "failed:" << status
               << (message ? QString::fromCFString(message) : QString());
    if (message) {
        CFRelease(message);
    }
}
} // namespace

Sync::KeyVault::Status loadPlatformKey(const QString& account, QByteArray* key)
{
    CFMutableDictionaryRef query = itemQuery(account);
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef result = nullptr;
    const OSStatus status = SecItemCopyMatching(query, &result);
    CFRelease(query);
    if (status != errSecSuccess) {
        if (status != errSecItemNotFound) {
            logFailure("read", status);
        }
        return statusFor(status);
    }
    const auto data = static_cast<CFDataRef>(result);
    key->resize(int(CFDataGetLength(data)));
    CFDataGetBytes(data, CFRangeMake(0, CFDataGetLength(data)), reinterpret_cast<UInt8*>(key->data()));
    CFRelease(result);
    return Sync::KeyVault::Status::Ok;
}

Sync::KeyVault::Status storePlatformKey(const QString& account, const QByteArray& key)
{
    CFMutableDictionaryRef query = itemQuery(account);
    CFDataRef data = CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(key.constData()), key.size());
    CFStringRef label = toCFString(QStringLiteral("SnapTray Device Sync (%1)").arg(account));
    CFDictionarySetValue(query, kSecValueData, data);
    CFDictionarySetValue(query, kSecAttrLabel, label);
    // Not synchronizable: the key stays on this Mac.
    CFDictionarySetValue(query, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly);
    CFRelease(data);
    CFRelease(label);
    const OSStatus status = SecItemAdd(query, nullptr);
    CFRelease(query);
    if (status == errSecDuplicateItem) {
        return Sync::KeyVault::Status::Ok;  // another instance stored one first; the caller reads it back
    }
    if (status != errSecSuccess) {
        logFailure("write", status);
    }
    return statusFor(status);
}

bool removePlatformKey(const QString& account)
{
    CFMutableDictionaryRef query = itemQuery(account);
    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    return status == errSecSuccess || status == errSecItemNotFound;
}

} // namespace SnapTray
