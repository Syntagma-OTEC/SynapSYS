/**
 * @file HubBadgeIcon.h
 * @brief A server's badge as a widget, in a Plexus Hub's palette (17g-5, D11): its icon, or its letter on its color.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QWidget>

/**
 * @class HubBadgeIcon
 * @brief Paints ui::plexus::paintHubBadge() at its own size; repaints when pictures decode.
 */
class HubBadgeIcon : public QWidget {
    Q_OBJECT
public:
    /**
     * @param side Its square's side (the boards' 14-20 px).
     * @param radius Its corners.
     */
    HubBadgeIcon(int side, qreal radius, QWidget* parent = nullptr);

    /** @brief Which server: its shown name, key and icon. */
    void setServer(const QString& shownName, const QByteArray& serverKey, const QString& iconHash);

    /** @return The name it is drawn for. */
    QString shownName() const { return name_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    qreal radius_;
    QString name_;
    QByteArray key_;
    QString icon_;
};
