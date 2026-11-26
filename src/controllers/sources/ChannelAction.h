/**
 * @file ChannelAction.h
 * @brief What the user may want to do in a channel, as ChannelSource::can() is asked it.
 * @author SashexSRB
 */
#pragma once

namespace synapsys::controller {

    /** One thing to do in the open channel. */
    enum class ChannelAction {
        Post,                  ///< Write messages.
        Attach,                ///< Attach files to them.
        Pin,                   ///< Pin and unpin messages.
        ManageMessages,        ///< Delete or settle other people's messages.
        CreateItems,           ///< Start an item; what that takes depends on the channel's type.
        ManageItems,           ///< Change or delete other people's items; what that takes depends on the channel's type.
        CreateAnnouncements,   ///< Post announcements.
        ManageAnnouncements,   ///< Change or delete other people's announcements.
        ManageChannel,         ///< Change the channel itself and its rooms.
        Join,                  ///< Join its call.
        Speak,                 ///< Talk in its call.
        Camera,                ///< Show a camera there.
        ShareScreen,           ///< Share a screen there.
        Whisper,               ///< Whisper to someone in the call.
        MuteMembers,           ///< Mute others, or stop what they show.
        DeafenMembers,         ///< Deafen others.
        MoveMembers,           ///< Move others between rooms.
        CreateRooms,           ///< Open temporary rooms.
    };

}
