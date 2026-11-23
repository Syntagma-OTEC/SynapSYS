/**
 * @file PersonPicture.h
 * @brief A person's round picture, with their presence in its corner when it is known, else their server's square.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/rows/PresenceAvatar.h"
#include "src/ui/base/rows/ServerIcon.h"

#include <QRect>
#include <QString>
#include <QWidget>

namespace synapsys::ui {

    /** @brief Whom to draw, and what is known of them. */
    struct PersonFace {
        QString name;        ///< Whose picture: their initial on their color while no picture is held.
        QString picture;     ///< Their picture as base64; empty for none.
        QString pictureKey;  ///< What the picture is cached under; the name when empty.
        ServerFace server;   ///< Their server when it is another one; an empty name for someone here.
        PresenceAvatar::Mark presence = PresenceAvatar::Mark::None; ///< Their presence when known; drawn instead of the server.
    };

    namespace personpicture {

        /** @return The key a linked server's person's picture is cached under: by its hash, never by a name. */
        QString linkedKey(const QString& pictureHash);

        /** @return A linked server's person: their picture from AvatarStore by @p pictureHash, their server by @p alias. */
        PersonFace linked(const QString& name, const QString& alias, const QString& pictureHash = QString());

        /** @return How far a server's square of @p badge reaches past the picture's corner. */
        int reach(int badge);

        /** @brief Paints @p face into @p box; a server's square is @p badge across, ringed in @p ring. */
        void paint(QPainter* painter, const QRect& box, const PersonFace& face, int badge, const QColor& ring);
    }

    /** @brief A person's picture as a widget; drawn again when a picture decodes. */
    class PersonPicture : public QWidget {
    public:
        /** @brief A picture of @p side with a server's square of @p badge, ringed in the theme color @p ringRole. */
        PersonPicture(int side, int badge, const QString& ringRole, QWidget* parent = nullptr);

        /** @brief Whom it shows. */
        void setPerson(const PersonFace& face);

        QSize sizeHint() const override;

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        int side_;
        int badge_;
        QString ringRole_;
        PersonFace face_;
    };
}
