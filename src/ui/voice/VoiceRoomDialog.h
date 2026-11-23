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
class QSpinBox;
class QWidget;
class RoleChips;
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

        // A stage: speakers and an audience that listens. Its limit is then the audience's, 1 to 200.
        bool stage = false;
        QVector<quint64> speakerRoles;  ///< Holders go straight on stage.
        int maxSpeakers = 6;            ///< 1 to 8.
        bool hands = true;              ///< Whether the audience may raise a hand.

        bool temporary = false;  ///< A new room: made temporary, when the form offered it.
    };

    /**
     * @param channelName The channel the room is in, to say so.
     * @param values What it holds now; for a new room, the channel's defaults.
     * @param isNew Whether it is a new room (no Delete).
     * @param temporary Whether it is, or will be, a temporary room, to say so.
     * @param canDelete Whether Delete room is offered.
     * @param offerTemporary Whether a new room may be made temporary with a switch (for those who manage the channel).
     */
    VoiceRoomDialog(synapsys::session::ClientSession* session, const QString& channelName, const Values& values,
                    bool isNew, bool temporary, bool canDelete, bool offerTemporary = false, QWidget* parent = nullptr);

    Values values() const;

private:
    void refreshState();

    synapsys::session::ClientSession* session_;
    QLineEdit* name_ = nullptr;
    QSlider* limit_ = nullptr;
    QLabel* limitValue_ = nullptr;
    QWidget* limitBox_ = nullptr;     ///< The people limit, for an open room.
    QButtonGroup* mode_ = nullptr;    ///< 0: open room, 1: stage.
    QWidget* stageBox_ = nullptr;     ///< What a stage has besides.
    RoleChips* speakers_ = nullptr;
    QSpinBox* maxSpeakers_ = nullptr;
    QSpinBox* audience_ = nullptr;
    ToggleSwitch* hands_ = nullptr;
    QButtonGroup* who_ = nullptr;
    RoleChips* roles_ = nullptr;
    ToggleSwitch* ptt_ = nullptr;
    ToggleSwitch* temporary_ = nullptr;  ///< Only when the form offers it.
    QPushButton* save_ = nullptr;
};
