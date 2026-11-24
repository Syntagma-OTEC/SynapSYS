/**
 * @file ServerSignInDialog.h
 * @brief The pop-up that signs in to a saved server this device keeps no sign-in for, without the sign-in page.
 *
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace synapsys::ui { class SecretField; }

/**
 * @class ServerSignInDialog
 * @brief Username, password and "Stay signed in" for one saved server; the switch goes on once it is accepted.
 */
class ServerSignInDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT

public:
    /** @brief Why it asks. */
    enum class Reason {
        Switch,   ///< To switch to the server; the current one stays until this works.
        Return    ///< To go back to the server left, after the switch from it failed.
    };

    /**
     * @param reason Why it asks.
     * @param server The server signed in to.
     * @param address Its address, as the server list shows it.
     * @param other The server stayed on (Switch), or the one that failed (Return).
     * @param username The account name to fill in; empty for none.
     */
    ServerSignInDialog(Reason reason, const QString& server, const QString& address, const QString& other,
                       const QString& username, QWidget* parent = nullptr);

    /** @brief Empties the password field. */
    ~ServerSignInDialog() override;

    QString username() const;

    /** @return The password typed at the confirm click, taken: empty after. */
    QString takePassword();

    bool remember() const;

private:
    QLineEdit* username_ = nullptr;
    synapsys::ui::SecretField* password_ = nullptr;
    QCheckBox* remember_ = nullptr;
    QString taken_;   ///< The password, from the confirm click until takePassword().
    QPushButton* confirm_ = nullptr;
};
