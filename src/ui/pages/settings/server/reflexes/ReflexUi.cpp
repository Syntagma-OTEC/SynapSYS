#include "ReflexUi.h"

#include "ReflexMedia.h"

#include "src/model/Role.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/ui/pages/settings/server/PermissionNames.h"
#include "src/media/AvatarCache.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/content/TextSanitize.h"

#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>

#include <cmath>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>

namespace synapsys::ui::reflexes {

    namespace {
        /** @return A colour at a fraction of its opacity. */
        QColor tint(QColor c, qreal alpha) {
            c.setAlphaF(alpha);
            return c;
        }

        /** @return @p a moved toward @p b by a share of ten. */
        QColor mixed(const QColor& a, const QColor& b, int tenthsOfB) {
            const auto mix = [tenthsOfB](int x, int y) { return (x * (10 - tenthsOfB) + y * tenthsOfB) / 10; };
            return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()));
        }
    }

    QPixmap glyph(Glyph which, int size, const QColor& colour, qreal ratio) {
        // Each glyph is one of the app's icons, by name.
        const char16_t* name = u"bolt";
        switch (which) {
            case Glyph::Join:     name = u"join"; break;
            case Glyph::Leave:    name = u"leave"; break;
            case Glyph::Role:     name = u"tag"; break;
            case Glyph::Message:  name = u"dm"; break;
            case Glyph::Bolt:     name = u"bolt"; break;
            case Glyph::Pause:    name = u"pause"; break;
            case Glyph::Plus:     name = u"plus"; break;
            case Glyph::Back:     name = u"chevron-left"; break;
            case Glyph::More:     name = u"more-vertical"; break;
            case Glyph::Command:  name = u"command"; break;
            case Glyph::Reply:    name = u"reply"; break;
            case Glyph::Branch:   name = u"branch"; break;
            case Glyph::Flag:     name = u"flag"; break;
            case Glyph::Person:   name = u"user"; break;
            case Glyph::Close:    name = u"close"; break;
            case Glyph::Clock:    name = u"timeout"; break;
            case Glyph::Smile:    name = u"react"; break;
            case Glyph::Database: name = u"database"; break;
            case Glyph::Mute:     name = u"block"; break;
            case Glyph::Play:     name = u"play"; break;
            case Glyph::Check:    name = u"read"; break;
            case Glyph::Skip:     name = u"chevron-right"; break;
            case Glyph::Lock:     name = u"lock"; break;
            case Glyph::Trash:    name = u"del"; break;
            case Glyph::Calendar: name = u"calendar"; break;
            case Glyph::List:     name = u"list"; break;
            case Glyph::Form:     name = u"form"; break;
            case Glyph::Shield:   name = u"shield"; break;
            case Glyph::Button:   name = u"button"; break;
            case Glyph::Thread:   name = u"thread"; break;
        }
        return synapsys::ui::iconPixmap(QStringView(name), size, colour, ratio);
    }

    QPixmap personaPixmap(const QString& base64, int size, qreal ratio) {
        const auto& theme = synapsys::theme::ThemeColors::instance();
        QPixmap pm(QSize(size, size) * ratio);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        QPainterPath circle;
        circle.addEllipse(QRectF(0, 0, size, size));

        // Bytes someone else chose: through the one decoder for those, which
        // takes only the picture kinds and sizes a profile picture may have.
        const QImage own = base64.isEmpty() ? QImage() : AvatarCache::decodeUntrusted(QByteArray::fromBase64(base64.toLatin1()));
        if (!own.isNull()) {
            p.setClipPath(circle);
            p.drawImage(QRect(0, 0, size, size), own);
            return pm;
        }

        p.fillPath(circle, theme.color(QStringLiteral("accent")));
        const int inner = size * 5 / 8;
        p.drawPixmap((size - inner) / 2, (size - inner) / 2, glyph(Glyph::Bolt, inner, theme.color(QStringLiteral("selected-text")), ratio));
        return pm;
    }

    bool isCommandName(const QString& name) {
        static const QRegularExpression re(QStringLiteral("\\A[a-z0-9][a-z0-9_-]{0,31}\\z"));
        return re.match(name).hasMatch();
    }

    Glyph triggerGlyph(const QString& kind) {
        if (kind == QLatin1String("member_leave")) return Glyph::Leave;
        if (kind == QLatin1String("role_given") || kind == QLatin1String("role_taken") || isPick(kind)) return Glyph::Role;
        if (kind == QLatin1String("command")) return Glyph::Command;
        if (kind == QLatin1String("message_action")) return Glyph::Flag;
        if (kind == QLatin1String("member_action")) return Glyph::Person;
        if (kind == QLatin1String("schedule")) return Glyph::Clock;
        if (kind == QLatin1String("message")) return Glyph::Message;
        if (kind == QLatin1String("reaction")) return Glyph::Smile;
        if (isListItem(kind)) return Glyph::List;
        if (kind == QLatin1String("post_published")) return Glyph::Clock;
        return Glyph::Join;
    }

    QString kindLabel(const QString& kind) {
        if (kind == QLatin1String("command")) return text("label.kindCommand");
        if (kind == QLatin1String("message_action") || kind == QLatin1String("member_action")) return text("label.kindAction");
        if (kind == QLatin1String("schedule")) return text("label.kindSchedule");
        return text("label.kindEvent");
    }

    QString lengthText(int seconds) {
        if (seconds < 60) return seconds == 1 ? text("label.oneSecond") : text("label.seconds").arg(seconds);
        if (seconds % 86400 == 0) {
            const int days = seconds / 86400;
            return days == 1 ? text("label.oneDay") : text("label.days").arg(days);
        }
        if (seconds % 3600 == 0) {
            const int hours = seconds / 3600;
            return hours == 1 ? text("label.oneHour") : text("label.hours").arg(hours);
        }
        const int minutes = std::max(1, seconds / 60);
        return minutes == 1 ? text("label.oneMinute") : text("label.minutes").arg(minutes);
    }

    QString whenText(qint64 ms) {
        if (ms <= 0) return text("label.never");
        const qint64 ago = (QDateTime::currentMSecsSinceEpoch() - ms) / 1000;
        if (ago < 60) return text("label.justNow");
        if (ago < 3600) return text("label.minutesAgo").arg(ago / 60);
        if (ago < 24 * 3600) return text("label.hoursAgo").arg(ago / 3600);
        return DateTimeFormat::instance().formatDate(QDateTime::fromMSecsSinceEpoch(ms).toLocalTime().date());
    }

    QString summaryLine(const QJsonObject& summary, const Names& names) {
        if (summary.value("unreadable").toBool()) return text("label.unreadable");

        const QJsonObject trigger = summary.value("trigger").toObject();
        const QString kind = trigger.value("kind").toString();
        const quint64 role = trigger.value("role").toString().toULongLong();

        QString when;
        if (kind == QLatin1String("member_leave"))        when = text("summary.whenLeaves");
        else if (kind == QLatin1String("role_given"))     when = text("summary.whenGiven").arg(names.role ? names.role(role) : QString());
        else if (kind == QLatin1String("role_taken"))     when = text("summary.whenTaken").arg(names.role ? names.role(role) : QString());
        else if (isPick(kind)) {
            const QString which = role && names.role ? names.role(role) : text("label.anyRole");
            when = text(kind == QLatin1String("role_picked") ? "summary.whenPicked" : "summary.whenDropped").arg(which);
        }
        else if (kind == QLatin1String("command"))        when = text("summary.whenCommand").arg(trigger.value("name").toString());
        else if (kind == QLatin1String("message_action")) when = text("summary.whenMessageAction").arg(trigger.value("label").toString());
        else if (kind == QLatin1String("member_action"))  when = text("summary.whenMemberAction").arg(trigger.value("label").toString());
        else if (kind == QLatin1String("schedule"))       when = scheduleText(trigger);
        else if (kind == QLatin1String("message"))
            when = trigger.value("words").toInt() > 0 ? text("summary.whenWords").arg(trigger.value("words").toInt()) : text("summary.whenMessage");
        else if (kind == QLatin1String("reaction"))       when = text("summary.whenReaction");
        else if (kind == QLatin1String("flood"))
            when = text("summary.whenFlood").arg(trigger.value("count").toInt()).arg(trigger.value("seconds").toInt());
        else if (kind == QLatin1String("mentions"))       when = text("summary.whenMentions").arg(trigger.value("count").toInt());
        else if (kind == QLatin1String("new_links"))      when = text("summary.whenNewLinks").arg(lengthText(trigger.value("seconds").toInt()));
        else if (kind == QLatin1String("join_wave"))
            when = text("summary.whenJoinWave").arg(trigger.value("count").toInt()).arg(trigger.value("seconds").toInt());
        else if (kind == QLatin1String("event_soon"))     when = text("summary.whenEventSoon").arg(lengthText(trigger.value("minutes").toInt() * 60));
        else if (kind == QLatin1String("post_published")) {
            const QJsonArray in = trigger.value("channels").toArray();
            when = text("summary.whenPostPublished").arg(in.size() == 1 && names.channel ? names.channel(in.first().toString().toULongLong())
                                                                                        : text("label.anyAnnouncements"));
        }
        else if (isListItem(kind)) {
            const QJsonArray in = trigger.value("channels").toArray();
            const QString where = in.size() == 1 && names.channel ? names.channel(in.first().toString().toULongLong()) : text("label.anyList");
            when = text(kind == QLatin1String("list_item_added") ? "summary.whenItemAdded"
                        : kind == QLatin1String("list_item_moved") ? "summary.whenItemMoved" : "summary.whenItemDone").arg(where);
        }
        else                                              when = text("summary.whenJoins");

        QStringList steps;
        for (const QJsonValue& v : summary.value("steps").toArray()) {
            const QJsonObject s = v.toObject();
            const QString step = s.value("kind").toString();
            const quint64 channel = s.value("channel").toString().toULongLong();
            const quint64 stepRole = s.value("role").toString().toULongLong();
            const QString roleName = names.role ? names.role(stepRole) : QString();

            const int buttons = s.value("buttons").toInt();
            if (step == QLatin1String("post")) {
                steps << (buttons > 0 ? text("summary.postButtons").arg(names.channel ? names.channel(channel) : QString(), QString::number(buttons))
                                      : text("summary.post").arg(names.channel ? names.channel(channel) : QString()));
            } else if (step == QLatin1String("give_role")) {
                const int seconds = s.value("seconds").toInt();
                steps << (seconds > 0 ? text("summary.giveFor").arg(roleName, lengthText(seconds)) : text("summary.give").arg(roleName));
            } else if (step == QLatin1String("take_role")) {
                steps << text("summary.take").arg(roleName);
            } else if (step == QLatin1String("reply")) {
                steps << (s.value("to").toString() == QLatin1String("channel") ? text("summary.replyInChannel") : text("summary.replyToUser"));
            } else if (step == QLatin1String("if")) {
                steps << text("summary.if");
            } else if (step == QLatin1String("wait")) {
                const int seconds = s.value("seconds").toInt();
                steps << (seconds > 0 ? text("summary.wait").arg(lengthText(seconds)) : text("summary.waitOption"));
            } else if (step == QLatin1String("change_value")) {
                steps << text("summary.changeValue").arg(s.value("value").toString());
            } else if (step == QLatin1String("add_line")) {
                steps << text("summary.addLine").arg(s.value("value").toString());
            } else if (step == QLatin1String("timeout")) {
                steps << text("summary.timeout");
            } else if (step == QLatin1String("ask_form")) {
                steps << text("summary.askForm");
            } else if (step == QLatin1String("slow_mode")) {
                steps << (s.value("seconds").toInt() > 0 ? text("summary.slowMode").arg(lengthText(s.value("seconds").toInt()))
                                                         : text("summary.slowModeOff"));
            } else if (step == QLatin1String("lock")) {
                steps << (s.value("locked").toBool(true) ? text("summary.lock") : text("summary.unlock"));
            } else if (step == QLatin1String("pause_invites")) {
                steps << (s.value("minutes").toInt() > 0 ? text("summary.pauseInvites") : text("summary.resumeInvites"));
            } else if (step == QLatin1String("delete")) {
                steps << (s.value("what").toString() == QLatin1String("recent") ? text("summary.deleteRecent") : text("summary.deleteMessage"));
            } else if (step == QLatin1String("create_thread")) {
                steps << (s.value("private").toBool() ? text("summary.createPrivateThread") : text("summary.createThread"));
            } else if (step == QLatin1String("create_poll")) {
                steps << text("summary.createPoll");
            } else if (step == QLatin1String("create_event")) {
                steps << text("summary.createEvent");
            } else if (step == QLatin1String("create_list_item")) {
                steps << text("summary.createListItem");
            } else if (step == QLatin1String("move_list_item")) {
                steps << text("summary.moveListItem");
            } else if (step == QLatin1String("lock_thread")) {
                steps << (s.value("locked").toBool(true) ? text("summary.lockThread") : text("summary.unlockThread"));
            } else if (step == QLatin1String("archive_thread")) {
                steps << (s.value("archived").toBool(true) ? text("summary.archiveThread") : text("summary.unarchiveThread"));
            } else if (step == QLatin1String("create_forum_post")) {
                steps << text("summary.createForumPost");
            } else if (step == QLatin1String("create_channel")) {
                steps << text("summary.createChannel");
            } else if (step == QLatin1String("delete_channel")) {
                steps << text("summary.deleteChannel");
            }
        }
        return when + QStringLiteral(" → ") + steps.join(QStringLiteral(", "));
    }

    bool pauseEndsByItself(const QJsonObject& summary) {
        return summary.value("pausedUntil").toDouble() > 0;
    }

    QString pauseText(const QJsonObject& summary, const Names& names) {
        if (!summary.contains("pause")) return {};
        const QJsonObject pause = summary.value("pause").toObject();
        const QString reason = pause.value("reason").toString();
        const QJsonObject args = pause.value("args").toObject();
        const QString saver = names.member ? names.member(summary.value("saver").toString().toULongLong()) : QString();

        if (reason == QLatin1String("RATE")) {
            const qint64 until = static_cast<qint64>(summary.value("pausedUntil").toDouble());
            return text("pause.rate").arg(DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(until).toLocalTime().time()));
        }
        if (reason == QLatin1String("FAILING")) return text("pause.failing");
        if (reason == QLatin1String("SAVER_LEFT")) return text("pause.saverLeft");
        if (reason == QLatin1String("SAVER_BANNED")) return text("pause.saverBanned");
        if (reason == QLatin1String("CHANNEL_GONE")) return text("pause.channelGone");
        if (reason == QLatin1String("ROLE_GONE")) return text("pause.roleGone");
        if (reason == QLatin1String("SAVER_LOST")) {
            if (args.contains("role"))
                return text("pause.lostRole").arg(saver, names.role ? names.role(args.value("role").toString().toULongLong()) : QString());
            if (args.contains("channel"))
                return text("pause.lostChannel").arg(saver,
                                                     names.channel ? names.channel(args.value("channel").toString().toULongLong()) : QString());
            const quint64 bit = model::permissionFromKey(args.value("permission").toString());
            return text("pause.lostPermission").arg(saver, bit ? synapsys::ui::permissionLabel(static_cast<model::Permission>(bit)) : QString());
        }
        return text("pause.other");
    }

    QString saveErrorText(const QString& error, const QJsonObject& details, const Names& names) {
        const quint64 role = details.value("role").toString().toULongLong();
        const quint64 channel = details.value("channel").toString().toULongLong();

        if (error == QLatin1String("TEMPLATE_MARKUP")) return text("error.templateMarkup");
        if (error == QLatin1String("INVALID_BUTTON")) return text("error.invalidButton");
        if (error == QLatin1String("INVALID_STYLE") || error == QLatin1String("INVALID_FIELD") || error == QLatin1String("INVALID_PROGRESS"))
            return text("error.invalidCard");
        if (error == QLatin1String("INVALID_FORM")) return text("error.invalidForm");
        if (error == QLatin1String("TAGS_REQUIRED")) return text("error.tagsRequired").arg(names.channel ? names.channel(channel) : QString());
        if (error == QLatin1String("COLUMN_NOT_FOUND") || error == QLatin1String("INVALID_COLUMN")) return text("error.columnNotFound");
        if (error == QLatin1String("TEMPLATE_VALUE")) return text("error.templateValue");
        if (error == QLatin1String("TEMPLATE_BRACE")) return text("error.templateBrace");
        if (error == QLatin1String("CHANNEL_NOT_FOUND")) return text("error.channelNotFound");
        if (error == QLatin1String("INVALID_CHANNEL")) return text("error.invalidChannel");
        if (error == QLatin1String("ROLE_NOT_FOUND")) return text("error.roleNotFound");
        if (error == QLatin1String("CANNOT_GRANT")) return text("error.cannotGrant").arg(names.role ? names.role(role) : QString());
        if (error == QLatin1String("FORBIDDEN") && details.value("permission").toString() == QLatin1String("attach_files"))
            return channel != 0 ? text("error.cannotAttachIn").arg(names.channel ? names.channel(channel) : QString())
                                : text("error.cannotAttach");
        if (error == QLatin1String("FORBIDDEN") && channel != 0)
            return text("error.cannotPost").arg(names.channel ? names.channel(channel) : QString());
        if (error == QLatin1String("MEDIA_INVALID") || error == QLatin1String("INVALID_MEDIA")) return text("error.mediaInvalid");
        if (error == QLatin1String("TOO_MANY_MEDIA")) return text("error.tooManyMedia").arg(kMaxMediaPerReflex);
        if (error == QLatin1String("FORBIDDEN")) return text("error.forbidden");
        if (error == QLatin1String("PERSONA_INVALID") || error == QLatin1String("INVALID_PERSONA")) return text("error.personaInvalid");
        if (error == QLatin1String("PERSONA_TAKEN")) return text("error.personaTaken");
        if (error == QLatin1String("PICTURE_INVALID")) return text("error.pictureInvalid");
        if (error == QLatin1String("TOO_MANY_REFLEXES")) return text("error.tooManyReflexes");
        if (error == QLatin1String("TOO_MANY_STEPS")) return text("error.tooManySteps");
        if (error == QLatin1String("INVALID_NAME")) return text("error.invalidName");
        if (error == QLatin1String("INVALID_TEXT")) return text("error.invalidText");
        if (error == QLatin1String("INVALID_CHANNEL")) return text("error.chooseChannel");
        if (error == QLatin1String("INVALID_ROLE")) return text("error.chooseRole");
        if (error == QLatin1String("NOT_FOUND")) return text("error.notFound");
        if (error == QLatin1String("RATE_LIMITED")) return text("error.rateLimited");
        if (error == QLatin1String("TEMPLATE_FORMAT")) return text("error.templateFormat");
        if (error == QLatin1String("COMMAND_TAKEN")) return text("error.commandTaken");
        if (error == QLatin1String("TOO_MANY_COMMANDS")) return text("error.tooManyCommands");
        if (error == QLatin1String("INVALID_COMMAND")) return text("error.invalidCommand");
        if (error == QLatin1String("INVALID_DESCRIPTION")) return text("error.invalidDescription");
        if (error == QLatin1String("INVALID_OPTION")) return text("error.invalidOption");
        if (error == QLatin1String("INVALID_LABEL")) return text("error.invalidLabel");
        if (error == QLatin1String("INVALID_ICON")) return text("error.invalidIcon");
        if (error == QLatin1String("INVALID_CONDITION") || error == QLatin1String("INVALID_SUBJECT")) return text("error.invalidCondition");
        if (error == QLatin1String("TOO_DEEP")) return text("error.tooDeep");
        if (error == QLatin1String("INVALID_STEP")) return text("error.invalidStep");
        if (error == QLatin1String("INVALID_DURATION") || error == QLatin1String("INVALID_COOLDOWN")) return text("error.invalidDuration");
        if (error == QLatin1String("INVALID_EVENT")) return text("error.invalidEvent");
        if (error == QLatin1String("NEEDS_CONFIRM")) return text("error.needsConfirm");
        if (error == QLatin1String("INVALID_SCHEDULE")) return text("error.invalidSchedule");
        if (error == QLatin1String("INVALID_WORDS")) return text("error.invalidWords");
        if (error == QLatin1String("INVALID_EMOJI")) return text("error.invalidEmoji");
        if (error == QLatin1String("VALUE_NOT_FOUND")) return text("error.valueNotFound");
        if (error == QLatin1String("INVALID_AMOUNT")) return text("error.invalidAmount");
        if (error == QLatin1String("INVALID_NOTES")) return text("error.invalidNotes");
        if (error == QLatin1String("VALUE_TAKEN")) return text("error.valueTaken");
        if (error == QLatin1String("TOO_MANY_VALUES")) return text("error.tooManyValues");
        if (error == QLatin1String("INVALID_RANGE")) return text("error.invalidRange");
        if (error == QLatin1String("VALUE_FIXED")) return text("error.valueFixed");
        if (error == QLatin1String("VALUE_IN_USE")) {
            // Reflex names, as the server sent them: each on one line, short, and a few.
            QStringList users;
            for (const QJsonValue& v : details.value("usedBy").toArray()) {
                if (users.size() == 5) break;
                users << QStringLiteral("“%1”").arg(synapsys::text::displayName(v.toString(), 40));
            }
            return text("error.valueInUse").arg(users.join(QStringLiteral(", ")));
        }
        if (error == QLatin1String("OFF")) return text("error.off");
        if (error == QLatin1String("TOO_LARGE")) return text("error.tooLarge");
        if (error == QLatin1String("COOLDOWN") || error == QLatin1String("PAUSED")) return useErrorText(error, QString(), 0);

        // A code this client does not know is the server's own words, and those are not shown.
        return text("error.unknown");
    }

    QString useErrorText(const QString& error, const QString& option, int retryAfterSeconds) {
        // An option is named only in an option's own shape: anything else is
        // the server's words, which are not shown.
        static const QRegularExpression optionShape(QStringLiteral("\\A[a-z0-9][a-z0-9_-]{0,31}\\z"));
        const bool namesOption = optionShape.match(option).hasMatch();

        if (error == QLatin1String("COOLDOWN")) return text("use.cooldown").arg(std::max(1, retryAfterSeconds));
        if (error == QLatin1String("OPTION_REQUIRED") && namesOption) return text("use.optionRequired").arg(option);
        if (error == QLatin1String("INVALID_OPTION") && namesOption) return text("use.invalidOption").arg(option);
        if (error == QLatin1String("PAUSED")) return text("use.paused");
        if (error == QLatin1String("SERVER_BUSY")) return text("use.busy");
        if (error == QLatin1String("BUSY")) return text("use.tooBusy").arg(std::max(1, retryAfterSeconds));
        if (error == QLatin1String("RULES_NOT_AGREED")) return text("use.rulesNotAgreed");
        if (error == QLatin1String("TIMED_OUT")) return text("use.timedOut");
        if (error == QLatin1String("CHANNEL_LOCKED")) return text("use.locked");
        if (error == QLatin1String("MESSAGE_NOT_FOUND")) return text("use.messageGone");
        if (error == QLatin1String("USER_NOT_FOUND")) return text("use.memberGone");
        if (error == QLatin1String("RATE_LIMITED")) return text("error.rateLimited");
        if (error == QLatin1String("NOT_FOUND") || error == QLatin1String("CHANNEL_NOT_FOUND") || error == QLatin1String("FORBIDDEN"))
            return text("use.notHere");
        return text("use.unknown");
    }

    QVector<QPair<QString, QVector<ValueInfo>>> valueGroups(const QString& triggerKind, const QVector<OptionInfo>& options,
                                                            const QVector<SavedValueInfo>& saved, int formQuestions, bool presser,
                                                            bool madeChannel) {
        QVector<QPair<QString, QVector<ValueInfo>>> groups;
        const bool used = isUsed(triggerKind);

        // Who used it, first, for what a person uses.
        if (used)
            groups.append({ text("values.user"), {
                { QStringLiteral("user.mention"), text("value.userMention"), text("example.userMention") },
                { QStringLiteral("user.name"), text("value.userName"), text("example.userName") },
                { QStringLiteral("user.username"), text("value.userUsername"), text("example.userUsername") } } });

        // A command's options, each as its type has them.
        if (triggerKind == QLatin1String("command") && !options.isEmpty()) {
            QVector<ValueInfo> values;
            for (const OptionInfo& o : options) {
                const QString key = QStringLiteral("option.") + o.name;
                const QString example = text(QStringLiteral("example.option.%1").arg(o.type).toLatin1().constData());
                if (o.type == QLatin1String("member")) {
                    values.append({ key + QStringLiteral(".mention"), valueLabel(key + QStringLiteral(".mention"), {}), example });
                    values.append({ key + QStringLiteral(".name"), valueLabel(key + QStringLiteral(".name"), {}), text("example.memberName") });
                } else {
                    values.append({ key, valueLabel(key, {}), example });
                    if (o.type == QLatin1String("role") || o.type == QLatin1String("channel"))
                        values.append({ key + QStringLiteral(".name"), valueLabel(key + QStringLiteral(".name"), {}),
                                        text(o.type == QLatin1String("role") ? "example.roleName" : "example.channelName") });
                }
            }
            groups.append({ text("values.options"), values });
        }

        // The message an action was used on, written or reacted to, and who wrote it.
        if (hasMessage(triggerKind))
            groups.append({ text("values.message"), {
                { QStringLiteral("message.text"), text("value.messageText"), text("example.messageText") },
                { QStringLiteral("message.author"), text("value.messageAuthor"), text("example.memberMention") },
                { QStringLiteral("message.channel"), text("value.messageChannel"), text("example.channel") } } });

        // The member it is about; a command's is whoever used it, so it has none of its own, and a schedule's nobody.
        if (triggerKind != QLatin1String("command") && hasMember(triggerKind)) {
            const QString heading = triggerKind == QLatin1String("member_leave")   ? text("values.memberLeft")
                                  : triggerKind == QLatin1String("member_join")    ? text("values.memberJoined")
                                  : triggerKind == QLatin1String("member_action")  ? text("values.memberPicked")
                                  : triggerKind == QLatin1String("message_action") ? text("values.messageAuthor")
                                                                                   : text("values.member");
            groups.append({ heading, {
                { QStringLiteral("member.mention"), text("value.memberMention"), text("example.memberMention") },
                { QStringLiteral("member.name"), text("value.memberName"), text("example.memberName") },
                { QStringLiteral("member.username"), text("value.memberUsername"), text("example.memberUsername") } } });
        }

        QVector<ValueInfo> server{
            { QStringLiteral("server.name"), text("value.serverName"), text("example.serverName") },
            { QStringLiteral("server.members"), text("value.serverMembers"), text("example.serverMembers") },
            { QStringLiteral("channel:"), text("value.channel"), text("example.channel") } };
        groups.append({ text("values.server"), server });

        QVector<ValueInfo> run{ { QStringLiteral("date"), text("value.date"), text("example.date") } };
        if (hasPlace(triggerKind)) run.append({ QStringLiteral("here"), text("value.here"), text("example.channel") });
        if (triggerKind == QLatin1String("flood") || triggerKind == QLatin1String("mentions") || triggerKind == QLatin1String("join_wave"))
            run.append({ QStringLiteral("trigger.count"), text("value.triggerCount"), text("example.count") });
        if (triggerKind == QLatin1String("join_wave"))
            run.append({ QStringLiteral("trigger.joined"), text("value.joined"), text("example.joined") });
        groups.append({ text("values.thisRun"), run });

        // The channel an earlier step made.
        if (madeChannel)
            groups.append({ text("values.newChannel"), {
                { QStringLiteral("new.channel"), text("value.newChannel"), text("example.channel") },
                { QStringLiteral("new.name"), text("value.newChannelName"), text("example.channelName") } } });

        // The role picked or dropped.
        if (isPick(triggerKind))
            groups.append({ text("values.role"), { { QStringLiteral("role.name"), text("value.roleName"), text("example.roleName") } } });

        // The post that went out.
        if (triggerKind == QLatin1String("post_published"))
            groups.append({ text("values.post"), {
                { QStringLiteral("post.title"), text("value.postTitle"), text("example.postTitle") },
                { QStringLiteral("post.channel"), text("value.postChannel"), text("example.postChannel") } } });

        // The list item added, moved or done.
        if (isListItem(triggerKind))
            groups.append({ text("values.item"), {
                { QStringLiteral("item.title"), text("value.itemTitle"), text("example.itemTitle") },
                { QStringLiteral("item.column"), text("value.itemColumn"), text("example.itemColumn") },
                { QStringLiteral("item.list"), text("value.itemList"), text("example.itemList") } } });

        // A calendar event about to start.
        if (triggerKind == QLatin1String("event_soon"))
            groups.append({ text("values.event"), {
                { QStringLiteral("event.title"), text("value.eventTitle"), text("example.eventTitle") },
                { QStringLiteral("event.start"), text("value.eventStart"), text("example.eventStart") },
                { QStringLiteral("event.going"), text("value.eventGoing"), text("example.joined") } } });

        // What a form was answered with, all of it or one answer.
        if (formQuestions >= 0) {
            QVector<ValueInfo> answers{ { QStringLiteral("form.answers"), text("value.formAnswers"), text("example.formAnswers") } };
            for (int i = 1; i <= formQuestions; ++i)
                answers.append({ QStringLiteral("form.%1").arg(i), text("value.formAnswer").arg(i), text("example.formAnswer") });
            groups.append({ text("values.form"), answers });
        }

        // Whoever pressed a button, where nobody else did anything.
        if (presser && !hasUser(triggerKind))
            groups.append({ text("values.presser"), {
                { QStringLiteral("user.mention"), text("value.userMention"), text("example.userMention") },
                { QStringLiteral("user.name"), text("value.userName"), text("example.userName") } } });

        // Saved values: whoever the run is about, the server's, and a number's ranks.
        const QString subject = triggerKind == QLatin1String("command") || !hasMember(triggerKind) ? QStringLiteral("user")
                                                                                                  : QStringLiteral("member");
        QVector<ValueInfo> remembered;
        for (const SavedValueInfo& v : saved) {
            if (!v.perMember) {
                remembered.append({ QStringLiteral("server.value.") + v.key, valueLabel(QStringLiteral("server.value.") + v.key, {}),
                                    text(v.number ? "example.savedNumber" : "example.savedLine") });
                continue;
            }
            if (v.number) {
                remembered.append({ QStringLiteral("top.") + v.key, valueLabel(QStringLiteral("top.") + v.key, {}), text("example.top") });
                remembered.append({ QStringLiteral("count.") + v.key, valueLabel(QStringLiteral("count.") + v.key, {}), text("example.count") });
            }
            if (!hasMember(triggerKind)) continue;

            // Whoever it is about, and each member a command's options name.
            QStringList subjects{ subject };
            if (triggerKind == QLatin1String("command"))
                for (const OptionInfo& o : options)
                    if (o.type == QLatin1String("member")) subjects << QStringLiteral("option.") + o.name;
            for (const QString& s : subjects) {
                const QString who = s + QStringLiteral(".value.") + v.key;
                remembered.append({ who, valueLabel(who, {}), text(v.number ? "example.savedNumber" : "example.savedLine") });
                if (v.number) {
                    const QString rank = s + QStringLiteral(".rank.") + v.key;
                    remembered.append({ rank, valueLabel(rank, {}), text("example.rank") });
                }
            }
        }
        if (!remembered.isEmpty()) groups.append({ text("values.saved"), remembered });
        return groups;
    }

    QString formatLabel(const QString& format) {
        if (format == QLatin1String("upper")) return text("format.upperShort");
        if (format == QLatin1String("lower")) return text("format.lowerShort");
        if (format == QLatin1String("thousands")) return text("format.thousandsShort");
        if (format == QLatin1String("ordinal")) return text("format.ordinalShort");
        if (format.startsWith(QLatin1String("plural:")))
            return format.section(QLatin1Char(':'), 1, 1) + QLatin1Char('/') + format.section(QLatin1Char(':'), 2, 2);
        return format;
    }

    QString valueLabel(const QString& key, const Names& names) {
        // A format after the bar shows after the value's own name.
        const int bar = key.indexOf(QLatin1Char('|'));
        if (bar >= 0) return valueLabel(key.left(bar), names) + QStringLiteral(" · ") + formatLabel(key.mid(bar + 1));

        if (key.startsWith(QLatin1String("channel:")))
            return names.channel ? names.channel(key.mid(8).toULongLong()) : QStringLiteral("#?");

        // A saved value: whose, and which, as "Member · points", "Rank in points", "Top by points".
        const QStringList dotted = key.split(QLatin1Char('.'));
        if (dotted.size() == 2 && dotted[0] == QLatin1String("top")) return text("value.top").arg(dotted[1]);
        if (dotted.size() == 2 && dotted[0] == QLatin1String("count")) return text("value.count").arg(dotted[1]);
        if (dotted.size() >= 3 && (dotted[dotted.size() - 2] == QLatin1String("value") || dotted[dotted.size() - 2] == QLatin1String("rank"))) {
            const QString owner = dotted.mid(0, dotted.size() - 2).join(QLatin1Char('.'));
            const QString whose = owner == QLatin1String("server") ? text("value.server")
                                : owner == QLatin1String("member") ? text("value.member")
                                : owner == QLatin1String("user") ? text("value.user")
                                : text("value.option").arg(dotted.value(1));
            return dotted[dotted.size() - 2] == QLatin1String("rank") ? text("value.rankOf").arg(whose, dotted.last())
                                                                    : QStringLiteral("%1 · %2").arg(whose, dotted.last());
        }

        // An option by its name, and the part of it: "Option · who · mention".
        if (key.startsWith(QLatin1String("option."))) {
            const QStringList parts = key.split(QLatin1Char('.'));
            QString label = text("value.option").arg(parts.value(1));
            if (parts.size() > 2) label += QStringLiteral(" · ") + text(QStringLiteral("part.%1").arg(parts.value(2)).toLatin1().constData());
            return label;
        }
        for (const QString& kind : { QStringLiteral("command"), QStringLiteral("message_action"), QStringLiteral("member_join"),
                                     QStringLiteral("join_wave"), QStringLiteral("event_soon"), QStringLiteral("list_item_added") })
            for (const auto& group : valueGroups(kind, {}, {}, 20, false, true))
                for (const ValueInfo& v : group.second)
                    if (v.key == key) return v.label;
        return key;
    }

    QPixmap valueChip(const QString& label, const QFont& font, qreal ratio, bool inText) {
        const auto& theme = synapsys::theme::ThemeColors::instance();

        // The teal of the boards, settled into the theme: a faint wash, a darker edge, and the
        // label drawn toward the bright text so it reads on light themes as on dark ones.
        const QColor teal(0x5e, 0xc4, 0xb6);
        const QColor ink = mixed(teal, theme.color(QStringLiteral("text-bright")), 3);

        const QFontMetricsF fm(font);
        constexpr qreal padX = 7, padY = 4;
        const QSizeF size(std::ceil(fm.horizontalAdvance(label) + 2 * padX), std::ceil(fm.height() + 2 * padY));

        // In text, the layout puts a mid-aligned picture's top (height + x-height / 2) / 2 above
        // the line's baseline: the label goes exactly there, level with the words beside it.
        // Elsewhere it is simply in the middle.
        const qreal baseline = inText ? (size.height() + fm.xHeight() / 2.0) / 2.0
                                      : (size.height() + fm.capHeight()) / 2.0;

        QPixmap pm((size * ratio).toSize());
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);

        // The box as far above the capitals as below the baseline: the letters in its middle.
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal middle = baseline - fm.capHeight() / 2.0;
        const qreal half = std::min<qreal>(fm.capHeight() / 2.0 + padY + 1, std::min(middle, size.height() - middle) - 0.5);
        const QRectF box(0.5, middle - half, size.width() - 1, 2 * half);
        p.setPen(QPen(tint(teal, 0.40), 1));
        p.setBrush(tint(teal, 0.13));
        p.drawRoundedRect(box, 5, 5);
        p.setFont(font);
        p.setPen(ink);
        p.drawText(QPointF((size.width() - fm.horizontalAdvance(label)) / 2.0, baseline), label);
        return pm;
    }

    QString scheduleText(const QJsonObject& t) {
        const QString time = t.value("time").toString();
        const QString every = t.value("every").toString();
        if (every == QLatin1String("weekdays")) {
            QStringList days;
            for (const QJsonValue& d : t.value("days").toArray())
                days << QLocale().dayName(d.toInt(), QLocale::ShortFormat);
            return text("schedule.weekdays").arg(days.join(QStringLiteral(", ")), time);
        }
        if (every == QLatin1String("month")) return text("schedule.month").arg(t.value("day").toInt()).arg(time);
        if (every == QLatin1String("once")) {
            const QDate date = QDate::fromString(t.value("date").toString(), Qt::ISODate);
            return text("schedule.once").arg(DateTimeFormat::instance().formatDate(date), time);
        }
        return text("schedule.day").arg(time);
    }

    QString stepPlace(const QJsonArray& path) {
        if (path.isEmpty()) return {};
        QString out = text("place.step").arg(path.at(0).toInt() + 1);
        for (int i = 1; i + 1 < path.size(); i += 2)
            out += QStringLiteral(" · ") + text(path.at(i).toInt() == 0 ? "place.then" : "place.otherwise").arg(path.at(i + 1).toInt() + 1);
        return out;
    }

    QString runReasonText(const QString& reason, const QJsonObject& args, const Names& names) {
        const auto member = [&] { return names.member ? names.member(args.value("member").toString().toULongLong()) : QString(); };
        const auto role = [&] { return names.role ? names.role(args.value("role").toString().toULongLong()) : QString(); };
        const auto channel = [&] { return names.channel ? names.channel(args.value("channel").toString().toULongLong()) : QString(); };
        if (reason == QLatin1String("CONDITION")) return text("reason.condition").arg(args.value("index").toInt() + 1);
        if (reason == QLatin1String("CHANNEL_GONE")) return text("reason.channelGone");
        if (reason == QLatin1String("CHANNEL_LOCKED")) return text("reason.channelLocked").arg(channel());
        if (reason == QLatin1String("SAVER_LOST")) return text("reason.saverLost");
        if (reason == QLatin1String("SAVER_LEFT") || reason == QLatin1String("SAVER_BANNED")) return text("reason.saverLeft");
        if (reason == QLatin1String("ROLE_GONE")) return text("reason.roleGone");
        if (reason == QLatin1String("ROLE_CHANGED")) return text("reason.roleChanged");
        if (reason == QLatin1String("CANNOT_GRANT") || reason == QLatin1String("INSUFFICIENT_RANK"))
            return args.contains("role") ? text("reason.roleAbove").arg(role(), member()) : text("reason.memberAbove").arg(member());
        if (reason == QLatin1String("CANNOT_TIME_OUT_ADMIN")) return text("reason.admin").arg(member());
        if (reason == QLatin1String("TEXT_EMPTY")) return text("reason.textEmpty");
        if (reason == QLatin1String("POST_FAILED") || reason == QLatin1String("CANNOT_POST")) return text("reason.cannotPost");
        if (reason == QLatin1String("NO_MEMBER")) return text("reason.noMember");
        if (reason == QLatin1String("WAIT_OPTION")) return text("reason.waitOption");
        if (reason == QLatin1String("TOO_MANY_WAITING")) return text("reason.tooManyWaiting");
        if (reason == QLatin1String("VALUE_GONE")) return text("reason.valueGone");
        if (reason == QLatin1String("LIST_FULL")) return text("reason.listFull");
        if (reason == QLatin1String("TOO_MANY_STEPS")) return text("reason.tooManySteps");
        if (reason == QLatin1String("REFLEX_OFF")) return text("reason.reflexOff");
        if (reason == QLatin1String("CHANGED")) return text("reason.changed");
        if (reason == QLatin1String("STOPPED_BY_HAND"))
            return text("reason.stoppedBy").arg(names.member ? names.member(args.value("by").toString().toULongLong()) : QString());
        if (reason == QLatin1String("FORM_UNANSWERED")) return text("reason.formUnanswered");
        if (reason == QLatin1String("MESSAGE_NOT_FOUND")) return text("reason.messageGone");
        if (reason == QLatin1String("TAGS_REQUIRED")) return text("reason.tagsRequired").arg(channel());
        if (reason == QLatin1String("COLUMN_NOT_FOUND")) return text("reason.columnGone").arg(channel());
        if (reason == QLatin1String("THREAD_EXISTS")) return text("reason.threadExists");
        if (reason == QLatin1String("NOT_A_THREAD")) return text("reason.notAThread");
        if (reason == QLatin1String("THREAD_LIMIT") || reason == QLatin1String("EVENT_LIMIT")) return text("reason.limitReached");
        if (reason == QLatin1String("FORBIDDEN")) return text("reason.forbiddenThere").arg(channel());
        if (reason == QLatin1String("SERVER_BUSY")) return text("reason.serverBusy");
        if (reason == QLatin1String("CHANNELS_OFF")) return text("reason.channelsOff");
        if (reason == QLatin1String("ALREADY_OPEN")) return text("reason.alreadyOpen");
        if (reason == QLatin1String("TOO_FAST")) return text("reason.tooFast");
        if (reason == QLatin1String("CHANNEL_LIMIT")) return text("reason.channelLimit");
        if (reason == QLatin1String("NO_CHAIN")) return text("reason.noChain");
        if (reason == QLatin1String("NOT_MINE")) return text("reason.notMine");
        if (reason == QLatin1String("CREATE_FAILED")) return text("reason.createFailed");
        if (reason == QLatin1String("ROLE_NOT_FOUND")) return text("reason.roleNotFound");
        return text("reason.other").arg(reason);
    }

    QString testLineText(const QJsonObject& line, const Names& names) {
        const QString where = line.value("where").toString();
        const QString what = line.value("what").toString();
        const QJsonObject args = line.value("args").toObject();
        const auto member = [&](const char* key) {
            return names.member ? names.member(args.value(QLatin1String(key)).toString().toULongLong()) : QString();
        };

        if (where == QLatin1String("when")) {
            const QString who = member("member");
            if (what == QLatin1String("member_join")) return text("test.joined").arg(who);
            if (what == QLatin1String("member_leave")) return text("test.left").arg(who);
            if (what == QLatin1String("role_given"))
                return text("test.given").arg(who, names.role ? names.role(args.value("role").toString().toULongLong()) : QString());
            if (what == QLatin1String("role_taken"))
                return text("test.taken").arg(who, names.role ? names.role(args.value("role").toString().toULongLong()) : QString());
            if (isPick(what)) {
                const quint64 role = args.value("role").toString().toULongLong();
                const QString which = role && names.role ? names.role(role) : text("label.anyRole");
                return text(what == QLatin1String("role_picked") ? "test.picked" : "test.dropped").arg(who, which);
            }
            if (what == QLatin1String("schedule")) return text("test.schedule");
            if (what == QLatin1String("message") || what == QLatin1String("flood") || what == QLatin1String("mentions")
                || what == QLatin1String("new_links"))
                return text("test.message").arg(who);
            if (what == QLatin1String("reaction")) return text("test.reaction").arg(who);
            if (what == QLatin1String("join_wave")) return text("test.joinWave");
            if (what == QLatin1String("event_soon")) return text("test.eventSoon");
            if (what == QLatin1String("post_published")) return text("test.postPublished").arg(who);
            if (isListItem(what))
                return text(what == QLatin1String("list_item_added") ? "test.itemAdded"
                            : what == QLatin1String("list_item_moved") ? "test.itemMoved" : "test.itemDone").arg(who);
            return text("test.used").arg(who);
        }
        if (where == QLatin1String("only_if"))
            return text(line.value("ok").toBool() ? "test.conditionYes" : "test.conditionNo").arg(line.value("index").toInt() + 1);

        if (what == QLatin1String("post") && args.value("into").toString() == QLatin1String("new")) return text("test.postIntoNew");
        if (what == QLatin1String("post")) {
            const QString channel = names.channel ? names.channel(args.value("channel").toString().toULongLong()) : QString();
            return args.value("buttons").toInt() > 0 ? text("test.postButtons").arg(channel, QString::number(args.value("buttons").toInt()))
                                                     : text("test.post").arg(channel);
        }
        const auto channelArg = [&] { return names.channel ? names.channel(args.value("channel").toString().toULongLong()) : QString(); };
        if (what == QLatin1String("ask_form")) return text("test.askForm").arg(args.value("questions").toInt());
        if (what == QLatin1String("mark")) return text("test.mark");
        if (what == QLatin1String("slow_mode"))
            return args.value("seconds").toInt() > 0
                ? text("test.slowMode").arg(lengthText(args.value("seconds").toInt()), lengthText(args.value("minutes").toInt() * 60))
                : text("test.slowModeOff");
        if (what == QLatin1String("lock")) return text("test.lock").arg(lengthText(args.value("minutes").toInt() * 60));
        if (what == QLatin1String("unlock")) return text("test.unlock");
        if (what == QLatin1String("lock_thread")) return text("test.lockThread");
        if (what == QLatin1String("unlock_thread")) return text("test.unlockThread");
        if (what == QLatin1String("archive_thread")) return text("test.archiveThread");
        if (what == QLatin1String("unarchive_thread")) return text("test.unarchiveThread");
        if (what == QLatin1String("pause_invites"))
            return args.value("minutes").toInt() > 0 ? text("test.pauseInvites").arg(lengthText(args.value("minutes").toInt() * 60))
                                                     : text("test.resumeInvites");
        if (what == QLatin1String("delete")) return text("test.delete").arg(args.value("count").toInt());
        if (what == QLatin1String("create_thread")) return text("test.createThread").arg(channelArg());
        if (what == QLatin1String("create_poll")) return text("test.createPoll").arg(channelArg());
        if (what == QLatin1String("create_event")) return text("test.createEvent").arg(channelArg());
        if (what == QLatin1String("create_list_item")) return text("test.createListItem").arg(channelArg());
        if (what == QLatin1String("move_list_item")) return text("test.moveListItem").arg(channelArg());
        if (what == QLatin1String("create_forum_post")) return text("test.createForumPost").arg(channelArg());
        if (what == QLatin1String("create_channel")) return text("test.createChannel").arg(args.value("category").toString());
        if (what == QLatin1String("delete_channel")) return args.value("minutes").toInt() > 0 ? text("test.deleteChannelLater").arg(lengthText(args.value("minutes").toInt() * 60)) : text("test.deleteChannel");
        if (what == QLatin1String("refused")) return runReasonText(args.value("reason").toString(), args, names);
        if (what == QLatin1String("reply_user")) return text("test.replyUser");
        if (what == QLatin1String("reply_channel")) return text("test.replyChannel");
        if (what == QLatin1String("give_role") || what == QLatin1String("take_role"))
            return text(what == QLatin1String("give_role") ? "test.give" : "test.take")
                .arg(names.role ? names.role(args.value("role").toString().toULongLong()) : QString(), member("member"));
        if (what == QLatin1String("if")) return text(args.value("holds").toBool() ? "test.ifYes" : "test.ifNo");
        if (what == QLatin1String("wait")) return text("test.wait").arg(lengthText(static_cast<int>(args.value("seconds").toDouble())));
        if (what == QLatin1String("change_value")) {
            const QString whose = args.value("member").toString() == QLatin1String("0") ? text("value.server") : member("member");
            // One call: a name holding "%3" stays as it is.
            return text("test.changeValue").arg(args.value("value").toString(), whose,
                                                QString::number(static_cast<qint64>(args.value("from").toDouble())),
                                                QString::number(static_cast<qint64>(args.value("to").toDouble())));
        }
        if (what == QLatin1String("add_line")) return text("test.addLine").arg(args.value("value").toString());
        if (what == QLatin1String("timeout"))
            return text("test.timeout").arg(member("member"), lengthText(args.value("seconds").toInt()));
        if (what == QLatin1String("fail")) return runReasonText(args.value("reason").toString(), args, names);
        return what;
    }

    QString changesText(const QJsonArray& changes) {
        QStringList out;
        for (const QJsonValue& v : changes) {
            const QString code = v.toString();
            const QString kind = code.section(QLatin1Char(':'), 0, 0);
            const int n = code.section(QLatin1Char(':'), 1, 1).toInt();
            if (kind == QLatin1String("step")) out << text("change.step").arg(n);
            else if (kind == QLatin1String("added")) out << text("change.added").arg(n);
            else if (kind == QLatin1String("removed")) out << text("change.removed").arg(n);
            else if (kind == QLatin1String("restored")) out << text("change.restored").arg(n);
            else out << text(QStringLiteral("change.%1").arg(kind).toLatin1().constData());
        }
        return out.isEmpty() ? text("change.nothing") : out.join(QStringLiteral("; "));
    }
}
