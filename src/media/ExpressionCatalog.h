/**
 * @file ExpressionCatalog.h
 * @brief The open server's emoji and stickers, and their pictures as they are drawn.
 * @author SashexSRB
 *
 * The list comes with the login and again whenever it changes. Each picture
 * is fetched by its hash the way avatars are, kept in the AvatarStore, which
 * checks it against that hash, and decoded here: a still once, a GIF as a
 * movie that runs only while something draws it.
 */

#pragma once

#include "src/model/Expressions.h"

#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QObject>
#include <QPixmap>
#include <QVector>

class PictureMovie;
class QTimer;

namespace synapsys::utils {

    /**
     * @class ExpressionCatalog
     * @brief Who the server's emoji and stickers are, and what they look like.
     */
    class ExpressionCatalog : public QObject {
        Q_OBJECT
    public:
        using Expression = synapsys::model::expressions::Expression;
        using Kind = synapsys::model::expressions::Kind;

        static ExpressionCatalog& instance();

        /** @brief Most emoji and stickers taken from a server; far more than any server allows. */
        static constexpr int kMaxExpressions = 5000;

        /** @brief Takes the server's list, as the protocol carries it: each id once, at most kMaxExpressions. */
        void setAll(const QJsonArray& expressions);

        /** @brief Forgets the list: no server is open. */
        void clear();

        /** @return A number that changes whenever the list does, for whatever was laid out from it. */
        int generation() const { return generation_; }

        /** @return Every emoji and sticker, oldest first. */
        const QVector<Expression>& all() const { return all_; }

        /** @return The emoji only, or the stickers only, oldest first. */
        QVector<Expression> ofKind(Kind kind) const;

        /**
         * @return The one with @p id, if the server has it, else nullptr.
         *
         * Looked up in a hash, as it is asked for per chip per paint; the
         * pointer holds until the list changes.
         */
        const Expression* byId(quint64 id) const;

        /** @return The emoji called @p name, without regard to case, else nullptr; valid as byId(). */
        const Expression* emojiNamed(const QString& name) const;

        /**
         * @brief What is typed, with each :name: of the server's emoji as the token that names it by id.
         *
         * Not inside code, where :name: is only text.
         */
        QString withTokens(const QString& typed) const;

        /** @return @p body with each emoji token as :name:, as it is typed. */
        static QString withNames(const QString& body);

        /** @return The hashes of pictures not held yet. */
        QStringList missingPictures() const;

        /**
         * @brief What one looks like now, to draw.
         *
         * An animated one moves for as long as it is asked for, and
         * framesAdvanced() says when to ask again.
         *
         * @param id Which.
         * @param edge The largest it may be drawn, either way, in device-independent pixels.
         * @param ratio The screen's device pixel ratio.
         * @return Null until its picture is here, or if there is none.
         */
        QPixmap picture(quint64 id, int edge, qreal ratio = 1.0, bool trimmed = false);

        /**
         * @brief How large the visible part of one's picture is, borders that are wholly transparent left out.
         *
         * For a still picture; an animation keeps its whole canvas, which a
         * later frame may fill. Empty until the picture is here.
         */
        QSize visibleSize(quint64 id);

    public slots:
        /** @brief Pictures arrived: whatever showed nothing may show them now. */
        void picturesStored();

    signals:
        /** @brief The list changed. */
        void changed();
        /** @brief Pictures are missing; fetch them by these hashes. */
        void picturesNeeded(const QStringList& hashes);
        /** @brief Something drawn changed: an animation moved, or a picture arrived. */
        void framesAdvanced();

    private:
        ExpressionCatalog();

        struct Movie {
            PictureMovie* movie = nullptr;
            qint64        lastShownMs = 0;
        };

        /** @brief The picture, decoded, unscaled: a still, or a movie's current frame. */
        QImage frameOf(const Expression& e);
        void sweep();

        /** @brief Builds the two lookups from all_; after every change to it. */
        void reindex();

        QVector<Expression> all_;
        QHash<quint64, int> indexById_;      ///< Into all_.
        QHash<QString, int> emojiByName_;    ///< Lower-cased name to the first emoji of it, into all_.
        QHash<QString, QImage> stills_;  ///< By hash.
        QHash<QString, Movie> movies_;   ///< By hash.
        QHash<QString, QPixmap> scaled_; ///< By hash|edge|ratio|frame.
        QHash<QString, QRect> visible_;  ///< By hash: the part of a still picture that is not transparent.

        /** @brief The visible part of @p frame for @p e; the whole of it for an animation. */
        QRect visibleRect(const Expression& e, const QImage& frame);
        QTimer* sweep_ = nullptr;
        int generation_ = 0;
        qint64 now() const;
    };

}
