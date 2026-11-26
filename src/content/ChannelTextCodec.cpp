#include "ChannelTextCodec.h"

#include <exception>

namespace synapsys::content {

QString ChannelTextCodec::wrap(const QString& plain) const {
    return QString::fromStdString(crypt_.msgEncrypt(plain.toStdString()));
}

std::optional<QString> ChannelTextCodec::unwrap(const QString& wrapped) const {
    if (wrapped.isEmpty()) return QString();
    // Text that will not open is not an error to let out: one bad message must not end the client of everyone who sees it.
    try {
        return QString::fromStdString(crypt_.msgDecrypt(wrapped.toStdString()));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

}
