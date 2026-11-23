/**
 * @file DevicesCard.h
 * @brief Settings › Security › Devices: the account's devices, renamed in place, removed, and linked (17d).
 * @author SashexSRB
 *
 * One row per device on the account's signed list: its name, "This device"
 * on the one this runs on, and what it runs on with when it was last seen.
 * Rename opens a field in the row; Remove, on every device but this one,
 * opens the pop-up that asks for the password. Under the rows a line on how
 * linking works, and Link a device, which opens the pop-up the new device's
 * six words are typed into; at the most devices the line says so and the
 * button is greyed out.
 *
 * Names are the user's own, kept on their devices only: shown as plain text.
 */

#pragma once

#include "src/ui/pages/settings/SettingsCard.h"

#include <QPointer>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace synapsys::controller { class DevicesController; class LinkController; class SyncLogController; }
class ToggleSwitch;
namespace synapsys::network { class SocketManager; }

namespace synapsys::ui {

    /**
     * @class DevicesCard
     * @brief The Devices card of the Security section.
     */
    class DevicesCard : public SettingsCard {
        Q_OBJECT
    public:
        /** @brief Builds the card, empty until attach(). */
        explicit DevicesCard(QWidget* parent = nullptr);

        /**
         * @brief Gives the card what it shows and acts on, and asks for the list.
         * @param devices The account's devices.
         * @param link Linking a device, for the Link a device pop-up.
         * @param socketManager The connection, for the password a removal takes.
         * @param ownName The account's name, as the pop-ups say it.
         */
        void attach(controller::DevicesController* devices, controller::LinkController* link,
                    network::SocketManager* socketManager, const QString& ownName);

        /** @brief Says everything again in the current language. */
        /**
         * @brief The sealed history's switch row and the gap line (17d-2).
         * @param sync The sync log; the row shows its switch, its size and whether a gap is open.
         */
        void attachSync(controller::SyncLogController* sync);

        void retranslate();

    protected:
        /** @brief Esc in the name field puts the name back. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief Builds the rows again from the controller, after the event that changed them. */
        void scheduleRebuild();

        /** @brief Builds the rows from the controller. */
        void rebuild();

        /** @brief Turns a row's name into a field. */
        void startRename(const QString& deviceId);

        /** @brief Keeps the name typed (or not) and turns the field back into the name. */
        void finishRename(bool keep);

        /** @brief Opens the Link a device pop-up. */
        void openLink();

        /** @brief Opens the pop-up that removes a device. */
        void openRemove(const QString& deviceId, const QString& label);

        /** @brief The switch row and the gap line as the sync log stands. */
        void refreshHistory();

        /** @brief Turning the switch off: asked first, in a pop-up. */
        void askHistoryOff();

        QPointer<controller::DevicesController> devices_;
        QPointer<controller::SyncLogController> sync_;
        QPointer<controller::LinkController> link_;
        QPointer<network::SocketManager> socketManager_;
        QString ownName_;

        /** @brief The rows, in a block of their own. */
        QWidget* list_ = nullptr;
        QVBoxLayout* rows_ = nullptr;

        /** @brief The line under the rows, and Link a device. */
        QLabel* hint_ = nullptr;
        QPushButton* linkButton_ = nullptr;

        QWidget* historyBlock_ = nullptr;
        QLabel* historyTitle_ = nullptr;
        QLabel* historyText_ = nullptr;
        QLabel* gapLine_ = nullptr;
        ToggleSwitch* historySwitch_ = nullptr;

        /** @brief The device being renamed, and its field; the text kept across a rebuild. */
        QString editing_;
        QPointer<QLineEdit> editor_;
        QString editText_;
        bool selectName_ = false;

        /** @brief A rebuild is on its way. */
        bool rebuildQueued_ = false;
    };

}
