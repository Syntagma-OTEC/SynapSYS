/**
 * @file VoiceRoomDialog.h
 * @brief A voice channel room's settings, for a new room or one that is there (board VCVoiceRoom).
 *
 * Name, people limit, who can join (everyone who may connect, or some roles,
 * shown as a tag on the room), and push to talk only. Deleting a room is here
 * too; its people go to the lobby.
 */

#pragma once

#include <QDialog>
#include <QVector>

namespace synapsys::session { class ClientSession; }

class QButtonGroup;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QWidget;
class RolePicker;
class ToggleSwitch;

/**
 * @class VoiceRoomDialog
 * @brief Asks for a room's settings; accepted to save, done(kDeleted) to delete it.
 */
class VoiceRoomDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief The result when Delete room was chosen. */
    static constexpr int kDeleted = 2;

    /** @brief The longest name, as the server takes it. */
    static constexpr int kMaxName = 48;

    /** @brief What the form holds. */
    struct Values {
        QString name;
        int limit = 0;              ///< 0: no limit.
        QVector<quint64> roles;     ///< Empty: everyone who can join the channel.
        bool pttOnly = false;
    };

    /**
     * @param channelName The channel the room is in, to say so.
     * @param values What it holds now; for a new room, the channel's defaults.
     * @param isNew Whether it is a new room (no Delete).
     * @param temporary Whether it is, or will be, a temporary room, to say so.
     * @param canDelete Whether Delete room is offered.
     */
    VoiceRoomDialog(synapsys::session::ClientSession* session, const QString& channelName, const Values& values,
                    bool isNew, bool temporary, bool canDelete, QWidget* parent = nullptr);

    Values values() const;

private:
    void rebuildPills();
    void refreshState();

    synapsys::session::ClientSession* session_;
    QLineEdit* name_ = nullptr;
    QSlider* limit_ = nullptr;
    QLabel* limitValue_ = nullptr;
    QButtonGroup* who_ = nullptr;
    QWidget* rolesRow_ = nullptr;
    QWidget* pills_ = nullptr;
    QPushButton* addRole_ = nullptr;
    RolePicker* picker_ = nullptr;
    ToggleSwitch* ptt_ = nullptr;
    QPushButton* save_ = nullptr;
    QVector<quint64> roles_;
};
