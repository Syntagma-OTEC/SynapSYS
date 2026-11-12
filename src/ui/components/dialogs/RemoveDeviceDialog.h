/**
 * @file RemoveDeviceDialog.h
 * @brief "Remove <device>?": what removing a device does, and the password it takes (linked devices, 17d).
 * @author SashexSRB
 *
 * The password makes the backup codes anew on the server before anything is
 * removed, so a wrong one removes nothing and says so here. Once the codes
 * are made, the new backup codes page opens behind the pop-up, saying the
 * removed device knew the old codes' key; the pop-up closes when the device
 * is off the list, or says why it is not.
 *
 * The same password step, with words of its own, also finishes a removal a
 * recovery began to make room (17d-3) and makes new codes after Start over:
 * the caller says what the credential is for, and calls done() or refused().
 */

#pragma once

#include <QDialog>
#include <QPointer>

#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;

namespace synapsys::controller { class DevicesController; }
namespace synapsys::network { class SocketManager; }

/**
 * @class RemoveDeviceDialog
 * @brief Asks for the password and removes one of the account's other devices.
 */
class RemoveDeviceDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the pop-up.
     * @param devices The account's devices.
     * @param socketManager The connection, which derives the password's credential.
     * @param deviceId The device to remove.
     * @param deviceLabel Its name as the card shows it.
     * @param ownName The account's name, as contacts see it in "<name> removed a device".
     * @param parent Parent widget.
     */
    RemoveDeviceDialog(synapsys::controller::DevicesController* devices, synapsys::network::SocketManager* socketManager,
                       const QString& deviceId, const QString& deviceLabel, const QString& ownName,
                       QWidget* parent = nullptr);

    /** @brief What the password step is for, when it is not a removal from the Devices card. */
    struct PasswordStep {
        QString title;    ///< The pop-up's title.
        QString text;     ///< What the password is for.
        QString button;   ///< The confirm button.
        QString busyButton;   ///< The confirm button while the credential is at work.
        std::function<void(const QString& credential)> submit;   ///< Takes the credential; done() or refused() follows.
    };

    /**
     * @brief Builds the password step alone (17d-3).
     * @param socketManager The connection, which derives the password's credential.
     * @param step What it is for.
     * @param parent Parent widget.
     */
    RemoveDeviceDialog(synapsys::network::SocketManager* socketManager, PasswordStep step, QWidget* parent = nullptr);

    /** @return Whether a password step of its own (not a removal from the Devices card) is open: it says its refusals. */
    static bool stepOpen() { return stepsOpen_ > 0; }

    /** @brief The credential did what it was for: the pop-up closes. */
    void done();

    /**
     * @brief It did not: why, under the field, and the pop-up can be used again.
     * @param error As failed() of DevicesController says it, or the server's own words.
     */
    void refused(const QString& error);

    /** @brief The password typed goes with the pop-up. */
    ~RemoveDeviceDialog() override;

    /** @return The board's width: the wrapped lines' own wish for more is not taken. */
    QSize sizeHint() const override { return QSize(minimumWidth(), QDialog::sizeHint().height()); }

private:
    /** @brief The pop-up's parts: title, text, the notes (none when empty), the field, the buttons. */
    void build(const QString& title, const QString& text, const QStringList& notes, const QString& button);

    /** @brief Derives the credential, then asks the controller to remove the device. */
    void submit();

    /**
     * @brief Greys the pop-up out while the removal is under way, or lets it be used again.
     * @param busy true while under way.
     */
    void setBusy(bool busy);

    /**
     * @brief Says inline why the device was not removed.
     * @param error A code of DevicesController::failed(), or the server's own words.
     */
    void showError(const QString& error);

    QPointer<synapsys::controller::DevicesController> devices_;
    QPointer<synapsys::network::SocketManager> socketManager_;
    QString deviceId_;
    QString deviceLabel_;
    PasswordStep step_;

    QLineEdit* password_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* remove_ = nullptr;

    /** @brief A removal is under way from this pop-up. */
    bool busy_ = false;

    /** @brief Password steps open (stepOpen()). */
    static inline int stepsOpen_ = 0;
};
