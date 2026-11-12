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
 */

#pragma once

#include <QDialog>
#include <QPointer>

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

    /** @brief The password typed goes with the pop-up. */
    ~RemoveDeviceDialog() override;

    /** @return The board's width: the wrapped lines' own wish for more is not taken. */
    QSize sizeHint() const override { return QSize(minimumWidth(), QDialog::sizeHint().height()); }

private:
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

    QLineEdit* password_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* remove_ = nullptr;

    /** @brief A removal is under way from this pop-up. */
    bool busy_ = false;
};
