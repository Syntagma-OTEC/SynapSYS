#include "ReflexUi.h"

#include "src/model/Role.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/pages/server/PermissionNames.h"
#include "src/utils/DateTimeFormat.h"

#include <QDateTime>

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

    Glyph triggerGlyph(const QString& kind) {
        if (kind == QLatin1String("member_leave")) return Glyph::Leave;
        if (kind == QLatin1String("role_given") || kind == QLatin1String("role_taken")) return Glyph::Role;
        return Glyph::Join;
    }

    QString kindLabel(const QString&) {
        // Every kind built so far is set off by something happening.
        return text("label.kindEvent");
    }

    QString lengthText(int seconds) {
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
        if (kind == QLatin1String("member_leave"))      when = text("summary.whenLeaves");
        else if (kind == QLatin1String("role_given"))   when = text("summary.whenGiven").arg(names.role ? names.role(role) : QString());
        else if (kind == QLatin1String("role_taken"))   when = text("summary.whenTaken").arg(names.role ? names.role(role) : QString());
        else                                            when = text("summary.whenJoins");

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
        return text("error.other").arg(error);
    }

    QVector<QPair<QString, QVector<ValueInfo>>> valueGroups(const QString& triggerKind) {
        const QString heading = triggerKind == QLatin1String("member_leave") ? text("values.memberLeft")
                              : triggerKind == QLatin1String("member_join")  ? text("values.memberJoined")
                                                                             : text("values.member");
        return {
            { heading, {
                { QStringLiteral("member.mention"), text("value.memberMention"), text("example.memberMention") },
                { QStringLiteral("member.name"), text("value.memberName"), text("example.memberName") },
                { QStringLiteral("member.username"), text("value.memberUsername"), text("example.memberUsername") } } },
            { text("values.server"), {
                { QStringLiteral("server.name"), text("value.serverName"), text("example.serverName") },
                { QStringLiteral("server.members"), text("value.serverMembers"), text("example.serverMembers") },
                { QStringLiteral("channel:"), text("value.channel"), text("example.channel") } } },
            { text("values.thisRun"), {
                { QStringLiteral("date"), text("value.date"), text("example.date") } } },
        };
    }

    QString valueLabel(const QString& key, const Names& names) {
        if (key.startsWith(QLatin1String("channel:")))
            return names.channel ? names.channel(key.mid(8).toULongLong()) : QStringLiteral("#?");
        for (const auto& group : valueGroups(QString()))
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
