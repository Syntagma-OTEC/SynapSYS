/**
 * @file ServerMenu.h
 * @brief The saved servers in a menu, as the server header's switcher shows them.
 *
 * @author SashexSRB
 */

#pragma once

#include <QString>
#include <QVector>

#include <functional>

class QMenu;

namespace synapsys::ui {

    /** @brief One saved server's row. */
    struct ServerMenuEntry {
        QString id;
        QString name;
        QString address;        ///< As the server list shows it.
        QString iconBase64;
        QString keys;           ///< "Ctrl+2"; empty past the ninth.
        bool current = false;   ///< Signed in to now: ticked, and not picked.
        bool asksPassword = false;  ///< No saved sign-in: picking it asks for the password.
        QString note;           ///< In place of the address when set: "Needs your password to come back".
    };

    /**
     * @brief Adds the "SAVED SERVERS" heading and a row per server to @p menu.
     * @param pick Called with a row's id once it is chosen; never for the current one.
     */
    void addServerRows(QMenu& menu, const QVector<ServerMenuEntry>& servers, const std::function<void(const QString&)>& pick);

}
