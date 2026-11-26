/**
 * @file ChannelTextCodec.h
 * @brief A channel's text as it travels: NCCrypt under the channel's key, which keeps it from casual eyes, not a lock.
 * @author SashexSRB
 */

#pragma once

#include "src/shared/NCCrypt.h"

#include <QString>

#include <optional>

namespace synapsys::content {

    /** @brief Wraps and unwraps text under one channel key; the only user of NCCrypt outside shared/. */
    class ChannelTextCodec {
    public:
        explicit ChannelTextCodec(uint32_t key) : crypt_(key) {}

        /** @return @p plain as it travels. */
        QString wrap(const QString& plain) const;

        /** @return @p wrapped as words; empty for empty; nullopt when it does not open. */
        std::optional<QString> unwrap(const QString& wrapped) const;

    private:
        mutable NCCrypt crypt_;
    };
}
