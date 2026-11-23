/**
 * @file HubJoinDialog.h
 * @brief "Join <hub>?" (17g-5, board HubJoin): an in-app pop-up saying where a hub lives, how big it is, which
 *        servers are in it, and what joining shares, before Join hub.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

#include <QByteArray>
#include <QString>
#include <QVector>

class QPushButton;

/**
 * @class HubJoinDialog
 * @brief Accepted: join.
 */
class HubJoinDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /** @brief A server chip. */
    struct Server {
        QString name;          ///< Its shown name.
        QString label;         ///< "kestrel · host", "syntagma · you".
        QByteArray key;
        QString icon;
    };

    /** @brief What the pop-up says. */
    struct Facts {
        QString hub;
        QString description;
        QString host;
        QByteArray hostKey;
        QString hostIcon;
        int servers = 0;
        int members = 0;
        int channels = -1;     ///< -1 while not known: that tile is left out.
        QString home;          ///< This server's name.
        QString address;       ///< "curator@syntagma".
        QVector<Server> chips;
    };

    explicit HubJoinDialog(const Facts& facts, QWidget* parent = nullptr);

    /** @return The Join hub button, for the UI harness. */
    QPushButton* joinButton() const { return join_; }

private:
    QPushButton* join_ = nullptr;
};
