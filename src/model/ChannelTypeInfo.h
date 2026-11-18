/**
 * @file ChannelTypeInfo.h
 * @brief What the client says and does per channel type, one row each.
 * @author SashexSRB
 *
 * Client-only: ChannelType.h is byte-identical with the server, so what only
 * the client needs lives here. A new type is a new row. The names are
 * translated in the "CreateChannelDialog" context, where they always were.
 */
#pragma once

#include <QCoreApplication>
#include <QString>

#include <iterator>

#include "src/model/ChannelType.h"

namespace synapsys::model {

    /** @brief What a server template's content bits mean in a channel of a type. */
    enum class TemplateItems {
        None,       ///< Nothing to post into.
        Messages,   ///< Posts, items or pages: Send makes them, Manage Messages manages them.
        Threads,    ///< Posts with a thread each: Send makes them, Manage Threads manages them.
        Events,     ///< Events: Create Events makes them, Manage Events manages them.
    };

    /**
     * @struct ChannelTypeInfo
     * @brief One channel type's row.
     */
    struct ChannelTypeInfo {
        ChannelType type;
        const char* name;          ///< Its name, untranslated.
        const char* description;   ///< What it is for, untranslated.
        TemplateItems templateItems;
    };

    /** @brief Every type's row, in ChannelType order. */
    inline constexpr ChannelTypeInfo kChannelTypeInfo[] = {
        { ChannelType::Text, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeText"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeTextDescription"), TemplateItems::None },
        { ChannelType::Announcements, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeAnnouncements"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeAnnouncementsDescription"), TemplateItems::Messages },
        { ChannelType::Forum, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeForum"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeForumDescription"), TemplateItems::Threads },
        { ChannelType::List, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeList"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeListDescription"), TemplateItems::Messages },
        { ChannelType::Docs, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeDocs"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeDocsDescription"), TemplateItems::Messages },
        { ChannelType::Media, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeMedia"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeMediaDescription"), TemplateItems::Threads },
        { ChannelType::Calendar, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeCalendar"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeCalendarDescription"), TemplateItems::Events },
        { ChannelType::Scheduling, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeScheduling"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeSchedulingDescription"), TemplateItems::Events },
        { ChannelType::Rules, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeRules"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeRulesDescription"), TemplateItems::None },
        { ChannelType::Voice, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeVoice"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeVoiceDescription"), TemplateItems::None },
        { ChannelType::Streaming, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeStreaming"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeStreamingDescription"), TemplateItems::None },
        { ChannelType::Roles, QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeRoles"),
          QT_TRANSLATE_NOOP("CreateChannelDialog", "label.typeRolesDescription"), TemplateItems::None },
    };

    /** @return Whether row i is type i, for every row and every type. */
    constexpr bool channelTypeRowsInOrder() {
        if (std::size(kChannelTypeInfo) != static_cast<size_t>(ChannelType::Roles) + 1) return false;
        for (size_t i = 0; i < std::size(kChannelTypeInfo); ++i)
            if (static_cast<size_t>(kChannelTypeInfo[i].type) != i) return false;
        return true;
    }
    static_assert(channelTypeRowsInOrder(), "kChannelTypeInfo has one row per ChannelType, in ChannelType order");

    /** @return @p type's row. */
    constexpr const ChannelTypeInfo& channelTypeInfo(ChannelType type) {
        return kChannelTypeInfo[static_cast<size_t>(type)];
    }

    /** @return @p type's name, translated. */
    inline QString channelTypeName(ChannelType type) {
        return QCoreApplication::translate("CreateChannelDialog", channelTypeInfo(type).name);
    }

    /** @return What @p type is for, translated. */
    inline QString channelTypeDescription(ChannelType type) {
        return QCoreApplication::translate("CreateChannelDialog", channelTypeInfo(type).description);
    }

}
