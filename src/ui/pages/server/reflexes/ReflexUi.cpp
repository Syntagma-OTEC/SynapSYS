#include "ReflexUi.h"

#include "src/model/Role.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/pages/server/PermissionNames.h"
#include "src/utils/DateTimeFormat.h"

#include <QDateTime>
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

        /** @brief A head and shoulders, drawn in a 24-unit square. */
        void person(QPainterPath& path) {
            path.addEllipse(QPointF(9, 7), 4, 4);
            path.moveTo(2, 21);
            path.cubicTo(2, 17, 5, 15, 9, 15);
            path.cubicTo(13, 15, 16, 17, 16, 21);
        }
    }

    QPixmap glyph(Glyph which, int size, const QColor& colour, qreal ratio) {
        QPixmap pm(QSize(size, size) * ratio);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.scale(size / 24.0, size / 24.0);
        p.setPen(QPen(colour, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);

        QPainterPath path;
        switch (which) {
            case Glyph::Join:
                person(path);
                path.moveTo(19, 8); path.lineTo(19, 14);
                path.moveTo(16, 11); path.lineTo(22, 11);
                break;
            case Glyph::Leave:
                person(path);
                path.moveTo(16, 11); path.lineTo(22, 11);
                break;
            case Glyph::Role:
                path.moveTo(3, 12); path.lineTo(3, 4); path.lineTo(11, 4); path.lineTo(21, 14); path.lineTo(13, 22);
                path.closeSubpath();
                path.addEllipse(QPointF(7.5, 7.5), 0.6, 0.6);
                break;
            case Glyph::Message:
                path.moveTo(4, 5); path.lineTo(20, 5); path.lineTo(20, 16); path.lineTo(9, 16); path.lineTo(4, 20);
                path.closeSubpath();
                break;
            case Glyph::Bolt:
                path.moveTo(13, 3); path.lineTo(5, 14); path.lineTo(11, 14); path.lineTo(10, 21); path.lineTo(18, 10);
                path.lineTo(12, 10); path.closeSubpath();
                break;
            case Glyph::Pause:
                path.moveTo(8, 5); path.lineTo(8, 19);
                path.moveTo(16, 5); path.lineTo(16, 19);
                break;
            case Glyph::Plus:
                path.moveTo(12, 5); path.lineTo(12, 19);
                path.moveTo(5, 12); path.lineTo(19, 12);
                break;
            case Glyph::Back:
                path.moveTo(15, 5); path.lineTo(8, 12); path.lineTo(15, 19);
                break;
            case Glyph::More:
                p.setPen(Qt::NoPen);
                p.setBrush(colour);
                for (qreal y : { 6.0, 12.0, 18.0 }) p.drawEllipse(QPointF(12, y), 1.6, 1.6);
                return pm;
            case Glyph::Command:
                path.addRoundedRect(QRectF(3, 3, 18, 18), 4, 4);
                path.moveTo(14, 7); path.lineTo(10, 17);
                break;
            case Glyph::Reply:
                path.moveTo(9, 7); path.lineTo(4, 12); path.lineTo(9, 17);
                path.moveTo(4, 12); path.lineTo(15, 12);
                path.cubicTo(18, 12, 20, 14, 20, 17); path.lineTo(20, 19);
                break;
            case Glyph::Branch:
                path.moveTo(6, 3); path.lineTo(6, 21);
                path.addEllipse(QPointF(18, 6), 2.5, 2.5);
                path.moveTo(18, 8.5); path.cubicTo(18, 14, 6, 12, 6, 17);
                break;
            case Glyph::Flag:
                path.moveTo(5, 21); path.lineTo(5, 4); path.lineTo(16, 4); path.lineTo(14, 8); path.lineTo(16, 12); path.lineTo(5, 12);
                break;
            case Glyph::Person:
                path.addEllipse(QPointF(12, 8), 4, 4);
                path.moveTo(4, 21);
                path.cubicTo(4, 16, 8, 14, 12, 14);
                path.cubicTo(16, 14, 20, 16, 20, 21);
                break;
            case Glyph::Close:
                path.moveTo(6, 6); path.lineTo(18, 18);
                path.moveTo(18, 6); path.lineTo(6, 18);
                break;
        }
        p.drawPath(path);
        return pm;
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

        QPixmap own;
        if (!base64.isEmpty() && own.loadFromData(QByteArray::fromBase64(base64.toLatin1()))) {
            p.setClipPath(circle);
            p.drawPixmap(QRect(0, 0, size, size), own);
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
        if (kind == QLatin1String("role_given") || kind == QLatin1String("role_taken")) return Glyph::Role;
        if (kind == QLatin1String("command")) return Glyph::Command;
        if (kind == QLatin1String("message_action")) return Glyph::Flag;
        if (kind == QLatin1String("member_action")) return Glyph::Person;
        return Glyph::Join;
    }

    QString kindLabel(const QString& kind) {
        if (kind == QLatin1String("command")) return text("label.kindCommand");
        if (kind == QLatin1String("message_action") || kind == QLatin1String("member_action")) return text("label.kindAction");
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
        else if (kind == QLatin1String("command"))        when = text("summary.whenCommand").arg(trigger.value("name").toString());
        else if (kind == QLatin1String("message_action")) when = text("summary.whenMessageAction").arg(trigger.value("label").toString());
        else if (kind == QLatin1String("member_action"))  when = text("summary.whenMemberAction").arg(trigger.value("label").toString());
        else                                              when = text("summary.whenJoins");

        QStringList steps;
        for (const QJsonValue& v : summary.value("steps").toArray()) {
            const QJsonObject s = v.toObject();
            const QString step = s.value("kind").toString();
            const quint64 channel = s.value("channel").toString().toULongLong();
            const quint64 stepRole = s.value("role").toString().toULongLong();
            const QString roleName = names.role ? names.role(stepRole) : QString();

            if (step == QLatin1String("post")) {
                steps << text("summary.post").arg(names.channel ? names.channel(channel) : QString());
            } else if (step == QLatin1String("give_role")) {
                const int seconds = s.value("seconds").toInt();
                steps << (seconds > 0 ? text("summary.giveFor").arg(roleName, lengthText(seconds)) : text("summary.give").arg(roleName));
            } else if (step == QLatin1String("take_role")) {
                steps << text("summary.take").arg(roleName);
            } else if (step == QLatin1String("reply")) {
                steps << (s.value("to").toString() == QLatin1String("channel") ? text("summary.replyInChannel") : text("summary.replyToUser"));
            } else if (step == QLatin1String("if")) {
                steps << text("summary.if");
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
                return text("pause.lostChannel").arg(saver, names.channel ? names.channel(args.value("channel").toString().toULongLong()) : QString());
            const quint64 bit = model::permissionFromKey(args.value("permission").toString());
            return text("pause.lostPermission").arg(saver, bit ? synapsys::ui::permissionLabel(static_cast<model::Permission>(bit)) : QString());
        }
        return text("pause.other");
    }

    QString saveErrorText(const QString& error, const QJsonObject& details, const Names& names) {
        const quint64 role = details.value("role").toString().toULongLong();
        const quint64 channel = details.value("channel").toString().toULongLong();

        if (error == QLatin1String("TEMPLATE_MARKUP")) return text("error.templateMarkup");
        if (error == QLatin1String("TEMPLATE_VALUE")) return text("error.templateValue");
        if (error == QLatin1String("TEMPLATE_BRACE")) return text("error.templateBrace");
        if (error == QLatin1String("CHANNEL_NOT_FOUND")) return text("error.channelNotFound");
        if (error == QLatin1String("ROLE_NOT_FOUND")) return text("error.roleNotFound");
        if (error == QLatin1String("CANNOT_GRANT")) return text("error.cannotGrant").arg(names.role ? names.role(role) : QString());
        if (error == QLatin1String("FORBIDDEN") && channel != 0)
            return text("error.cannotPost").arg(names.channel ? names.channel(channel) : QString());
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
        if (error == QLatin1String("INVALID_CONDITION") || error == QLatin1String("INVALID_SUBJECT")) return text("error.invalidCondition");
        if (error == QLatin1String("TOO_DEEP")) return text("error.tooDeep");
        if (error == QLatin1String("INVALID_STEP")) return text("error.invalidStep");
        if (error == QLatin1String("INVALID_DURATION") || error == QLatin1String("INVALID_COOLDOWN")) return text("error.invalidDuration");
        if (error == QLatin1String("NEEDS_CONFIRM")) return text("error.needsConfirm");
        return text("error.other").arg(error);
    }

    QString useErrorText(const QString& error, const QString& option, int retryAfterSeconds) {
        if (error == QLatin1String("COOLDOWN")) return text("use.cooldown").arg(std::max(1, retryAfterSeconds));
        if (error == QLatin1String("OPTION_REQUIRED")) return text("use.optionRequired").arg(option);
        if (error == QLatin1String("INVALID_OPTION")) return text("use.invalidOption").arg(option);
        if (error == QLatin1String("PAUSED")) return text("use.paused");
        if (error == QLatin1String("SERVER_BUSY")) return text("use.busy");
        if (error == QLatin1String("TIMED_OUT")) return text("use.timedOut");
        if (error == QLatin1String("CHANNEL_LOCKED")) return text("use.locked");
        if (error == QLatin1String("MESSAGE_NOT_FOUND")) return text("use.messageGone");
        if (error == QLatin1String("USER_NOT_FOUND")) return text("use.memberGone");
        if (error == QLatin1String("RATE_LIMITED")) return text("error.rateLimited");
        if (error == QLatin1String("NOT_FOUND") || error == QLatin1String("CHANNEL_NOT_FOUND") || error == QLatin1String("FORBIDDEN"))
            return text("use.notHere");
        return text("error.other").arg(error);
    }

    QVector<QPair<QString, QVector<ValueInfo>>> valueGroups(const QString& triggerKind, const QVector<OptionInfo>& options) {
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

        // The message an action was used on, and who wrote it.
        if (triggerKind == QLatin1String("message_action"))
            groups.append({ text("values.message"), {
                { QStringLiteral("message.text"), text("value.messageText"), text("example.messageText") },
                { QStringLiteral("message.author"), text("value.messageAuthor"), text("example.memberMention") },
                { QStringLiteral("message.channel"), text("value.messageChannel"), text("example.channel") } } });

        // The member it is about; a command's is whoever used it, so it has none of its own.
        if (triggerKind != QLatin1String("command")) {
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
        if (triggerKind == QLatin1String("command") || triggerKind == QLatin1String("message_action"))
            run.append({ QStringLiteral("here"), text("value.here"), text("example.channel") });
        groups.append({ text("values.thisRun"), run });
        return groups;
    }

    QString formatLabel(const QString& format) {
        if (format == QLatin1String("upper")) return text("format.upperShort");
        if (format == QLatin1String("lower")) return text("format.lowerShort");
        if (format == QLatin1String("thousands")) return text("format.thousandsShort");
        if (format == QLatin1String("ordinal")) return text("format.ordinalShort");
        if (format.startsWith(QLatin1String("plural:"))) return format.section(QLatin1Char(':'), 1, 1) + QLatin1Char('/') + format.section(QLatin1Char(':'), 2, 2);
        return format;
    }

    QString valueLabel(const QString& key, const Names& names) {
        // A format after the bar shows after the value's own name.
        const int bar = key.indexOf(QLatin1Char('|'));
        if (bar >= 0) return valueLabel(key.left(bar), names) + QStringLiteral(" · ") + formatLabel(key.mid(bar + 1));

        if (key.startsWith(QLatin1String("channel:")))
            return names.channel ? names.channel(key.mid(8).toULongLong()) : QStringLiteral("#?");

        // An option by its name, and the part of it: "Option · who · mention".
        if (key.startsWith(QLatin1String("option."))) {
            const QStringList parts = key.split(QLatin1Char('.'));
            QString label = text("value.option").arg(parts.value(1));
            if (parts.size() > 2) label += QStringLiteral(" · ") + text(QStringLiteral("part.%1").arg(parts.value(2)).toLatin1().constData());
            return label;
        }
        for (const QString& kind : { QStringLiteral("command"), QStringLiteral("message_action"), QStringLiteral("member_join") })
            for (const auto& group : valueGroups(kind))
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
}
