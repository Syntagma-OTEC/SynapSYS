/**
 * @file VoiceChannelEditor.h
 * @brief Channels settings › a voice channel › Voice: its sound quality and how its rooms go (board VCVoiceRoom).
 *
 * For Manage Channels. Changes are kept here until Save changes; the server's
 * answer comes back as the channel's rooms update.
 */

#pragma once

#include <QWidget>

class QButtonGroup;
class QSpinBox;
class ToggleSwitch;

namespace synapsys::ui { class SaveBar; }

/**
 * @class VoiceChannelEditor
 * @brief The Voice tab's form: bitrate, temporary rooms, most rooms, the default people limit.
 */
class VoiceChannelEditor : public QWidget {
    Q_OBJECT
public:
    /** @brief What the form holds. */
    struct Values {
        int bitrate = 96;          ///< kbps: 64, 96, 128 or 256.
        bool tempRooms = true;
        int maxRooms = 25;
        int defaultLimit = 0;

        bool operator==(const Values& o) const {
            return bitrate == o.bitrate && tempRooms == o.tempRooms && maxRooms == o.maxRooms && defaultLimit == o.defaultLimit;
        }
        bool operator!=(const Values& o) const { return !(*this == o); }
    };

    explicit VoiceChannelEditor(QWidget* parent = nullptr);

    /** @return The channel the form is for; 0 for none. */
    quint64 channel() const { return channel_; }

    /** @brief Shows @p channelId's settings as last heard; what is being changed for the same channel stays. */
    void setValues(quint64 channelId, const Values& saved);

    /** @return Whether something differs from what is saved. */
    bool dirty() const;

signals:
    void saveRequested(quint64 channelId, const Values& values);

private:
    Values current() const;
    void fill(const Values& v);
    void refreshDirty();

    quint64 channel_ = 0;
    Values saved_;
    QButtonGroup* bitrate_ = nullptr;
    ToggleSwitch* tempRooms_ = nullptr;
    QSpinBox* maxRooms_ = nullptr;
    QSpinBox* defaultLimit_ = nullptr;
    synapsys::ui::SaveBar* bar_ = nullptr;
};
