#pragma once

#include <QPixmap>
#include <QString>
#include <QStringList>

namespace synapsys::controller {

    /** A place's @ and # directory: whom and what a composer offers, and how mentions are written and read back. */
    class MentionCodec {
    public:
        virtual ~MentionCodec() = default;

        virtual QStringList candidates() const = 0;
        virtual QString label(const QString& name) const = 0;
        virtual QPixmap picture(const QString& name) const = 0;
        virtual QStringList channels() const = 0;

        /** @return What was typed with its mentions as the place's tokens. */
        virtual QString encode(const QString& typed) const = 0;

        /** @return A row's words with its mention tokens typed again, for an edit. */
        virtual QString typed(const QString& body) const = 0;
    };

}
