/**
 * @file AboutServerDialog.h
 * @brief About this server: who it is, and what its owner can do with Apoptosis Codes.
 * @author SashexSRB
 *
 * Opened from the server header's menu, and from "What this means" on the
 * register screen before anyone joins. Members are told whether the codes are
 * armed, that the owner's Second Apoptosis can erase the whole server, and what
 * no code can reach: messages already on other people's devices.
 */

#pragma once

#include <QDialog>

/**
 * @class AboutServerDialog
 * @brief The server's badge, name and address, its welcome message, and an APOPTOSIS card.
 */
class AboutServerDialog : public QDialog {
    Q_OBJECT

public:
    /** @brief What is known of the server where it is opened. */
    struct Info {
        QString name;          ///< As the server announced it.
        QString iconBase64;    ///< Its picture; empty for its initials.
        QString address;       ///< Where it is reached, as shown.
        QString motd;          ///< Its welcome message; empty before signing in.
        int members = -1;      ///< How many members; -1 when not known.
        int codes = -1;        ///< Apoptosis Codes: 1 armed, 0 off, -1 not known yet.
    };

    explicit AboutServerDialog(const Info& info, QWidget* parent = nullptr);
};
