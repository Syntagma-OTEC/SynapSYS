/**
 * @file ServerIcon.h
 * @brief A server as the app draws it everywhere, own or linked: its picture, or its letter on its color.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QColor>
#include <QPixmap>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <functional>

class QPainter;

namespace synapsys::ui {

    /** @brief Which server to draw, and what is known of its picture. */
    struct ServerFace {
        QString name;        ///< The name shown for it: its letter, and its color while its key is not known.
        QByteArray key;      ///< Its identity key: picks its color from the hub palette; empty when not known.
        QString iconBase64;  ///< Its picture in hand; empty for none.
        QString iconHash;    ///< A linked server's picture kept in AvatarStore; empty for none.
    };

    namespace servericon {

        /** @brief This server's name and picture, from its profile. */
        void setOwn(const QString& name, const QString& iconBase64);

        /** @brief This server's identity key: a face carrying it and no picture is drawn with the own picture. */
        void setOwnKey(const QByteArray& key);

        /** @return This server's face. */
        ServerFace own();

        /** @brief Where a linked server's picture is found by the alias it is shown with. */
        void setLinkedSource(std::function<QString(const QString& alias)> iconHashOf);

        /** @return The face of the linked server shown as @p alias. */
        ServerFace linked(const QString& alias);

        /** @return The color a server is drawn on in a hub: one of eight, picked by its key, alike on every client. */
        QColor hubColor(const QByteArray& serverKey);

        /** @brief Paints @p face into @p box with @p radius corners, inside an optional @p ring of @p ringWidth. */
        void paint(QPainter* painter, const QRectF& box, const ServerFace& face, qreal radius, const QColor& ring = QColor(),
                   qreal ringWidth = 0);

        /** @return @p face as a pixmap @p size across; @p ratio 0 is the app's. */
        QPixmap pixmap(const ServerFace& face, int size, qreal radius, qreal ratio = 0);
    }

    /** @brief A server's picture as a widget; drawn again when a picture decodes. */
    class ServerIcon : public QWidget {
    public:
        /** @brief A square of @p side with @p radius corners. */
        ServerIcon(int side, qreal radius, QWidget* parent = nullptr);

        /** @brief Which server it shows. */
        void setServer(const ServerFace& face);

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        qreal radius_;
        ServerFace face_;
    };
}
