#include "platform/SecretProtection.h"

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
            return {};
        }
        return takeBlob(out);
    };
    codec.unprotect = [](const QByteArray& sealed) -> std::optional<QByteArray> {
        DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE*>(const_cast<char*>(sealed.constData()))};
        DATA_BLOB out{};
        if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            return std::nullopt;
        }
        return takeBlob(out);
    };
    return codec;
}
#else
Sync::SecretCodec platformSecretCodec()
{
    return Sync::SecretCodec::plain();
}
#endif

} // namespace SnapTray
