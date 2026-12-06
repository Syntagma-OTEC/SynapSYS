/**
 * @file ReflexUi.h
 * @brief What the Reflexes pages share: their words, their glyphs and the value chip.
 * @author SashexSRB
 */
#pragma once

#include "src/model/Reflex.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLayout>
#include <QPixmap>
#include <QPushButton>
#include <QString>
#include <QStringList>

#include <functional>

namespace synapsys::ui::reflexes {

    using synapsys::model::reflex::Trigger;
    using synapsys::model::reflex::StepKind;

    /** @return A string of these pages, translated. */
    inline QString text(const char* key) {
        return QCoreApplication::translate("ReflexesSection", key);
    }

    /** @brief Limits the server holds them to; it checks them again. */
    inline constexpr int kMaxSteps = 40;
    inline constexpr int kMaxTextLength = 2000;
    inline constexpr int kMaxNameLength = 64;
    inline constexpr int kMaxPersonaLength = 32;
    inline constexpr int kMaxDepth = 3;
    inline constexpr int kMaxChoices = 100;
    inline constexpr int kMaxCommands = 25;
    inline constexpr int kMaxCommandName = 32;
    inline constexpr int kMaxDescription = 100;
    inline constexpr int kMaxOptions = 10;
    inline constexpr int kMaxOptionChoices = 25;
    inline constexpr int kMaxOptionChoiceLength = 100;
    inline constexpr int kMaxOptionText = 500;
    inline constexpr int kDefaultOptionText = 200;
    inline constexpr qint64 kMaxOptionNumber = 1000000000;
    inline constexpr int kMaxLabel = 40;
    inline constexpr int kMaxListed = 25;
    inline constexpr int kMaxConditions = 10;
    inline constexpr int kMaxOperand = 200;
    inline constexpr int kMaxNotes = 500;
    inline constexpr int kMaxSavedValues = 20;
    inline constexpr int kMaxWords = 25;
    inline constexpr int kMaxWaitSeconds = 30 * 24 * 3600;

    /** @brief The most a list of what the server sent shows: a row is a dozen widgets, and the server's word is not trusted to be short. */
    inline constexpr int kMaxRows = 500;

    /** @return The first @p max elements of @p array, all of it when it is not longer. */
    inline QJsonArray firstOf(const QJsonArray& array, int max = kMaxRows) {
        if (array.size() <= max) return array;

        QJsonArray out;
        for (int i = 0; i < max; ++i) out.append(array.at(i));
        return out;
    }

    /** @return Whether a reflex is set off by a person using it: a command or an action. */
    inline bool isUsed(Trigger t) { return t == Trigger::Command || t == Trigger::MessageAction || t == Trigger::MemberAction; }

    /** @return Whether a name is a command's or an option's: lower case letters, digits, - and _. */
    bool isCommandName(const QString& name);

    /** @brief The glyphs these pages draw. */
    enum class Glyph { Join, Leave, Role, Message, Bolt, Pause, Plus, Back, More, Command, Reply, Branch, Flag, Person, Close,
                       Clock, Smile, Database, Mute, Play, Check, Skip, Lock, Trash, Calendar, List, Form, Shield, Button,
                       Thread };

    /** @brief A glyph, stroked in one colour on a transparent square. */
    QPixmap glyph(Glyph glyph, int size, const QColor& colour, qreal ratio);

    /** @brief A reflex's picture in a circle, or the standard one: a lightning bolt on the accent. */
    QPixmap personaPixmap(const QString& base64, int size, qreal ratio);

    /** @return The glyph for what sets a reflex off. */
    Glyph triggerGlyph(Trigger trigger);

    /** @return The words for what sets it off, as the list's kind chip says it. */
    QString kindLabel(Trigger trigger);

    /** @brief A command's option, as the editor and the values panel need it. */
    struct OptionInfo {
        QString name;
        QString type;   ///< text, number, member, role, channel, choice, yesno
    };

    /** @brief A button laid out as a card, as tall as its layout at its width: a plain QPushButton sizes to its own text and cuts words off. */
    class CardButton : public QPushButton {
    public:
        /** @brief As wide as there is room for, down to what its words need; as tall as they then are. */
        explicit CardButton(QWidget* parent = nullptr) : QPushButton(parent) {
            QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
            policy.setHeightForWidth(true);
            setSizePolicy(policy);
        }

        QSize sizeHint() const override { return layout() ? layout()->totalSizeHint() : QPushButton::sizeHint(); }
        QSize minimumSizeHint() const override { return layout() ? layout()->totalMinimumSize() : QPushButton::minimumSizeHint(); }
        bool hasHeightForWidth() const override { return layout() ? layout()->hasHeightForWidth() : QPushButton::hasHeightForWidth(); }
        int heightForWidth(int width) const override {
            return layout() ? layout()->totalHeightForWidth(width) : QPushButton::heightForWidth(width);
        }
    };

    /** @brief A saved value, as the editor offers it. */
    struct SavedValueInfo {
        QString id;
        QString key;
        bool number = true;
        bool perMember = true;
    };

    /** @return Whether a member's message sets it off, as protection counts them: a flood, mentions, a link. */
    inline bool countsMessages(Trigger t) { return t == Trigger::Flood || t == Trigger::Mentions || t == Trigger::NewLinks; }

    /** @return Whether a member's message or reaction sets it off. */
    inline bool listens(Trigger t) { return t == Trigger::Message || t == Trigger::Reaction || countsMessages(t); }

    /** @return Whether a trigger has a member a run is about: all but a schedule, a join wave and an event soon. */
    inline bool hasMember(Trigger t) { return t != Trigger::Schedule && t != Trigger::JoinWave && t != Trigger::EventSoon; }

    /** @return Whether a role given or taken, by hand or picked in a Roles channel, sets it off. */
    inline bool isRoleChange(Trigger t) { return t == Trigger::RoleGiven || t == Trigger::RoleTaken || t == Trigger::RolePicked || t == Trigger::RoleDropped; }

    /** @return Whether a member picking or dropping a role in a Roles channel sets it off. */
    inline bool isPick(Trigger t) { return t == Trigger::RolePicked || t == Trigger::RoleDropped; }

    /** @return Whether a list item added, moved or done sets it off. */
    inline bool isListItem(Trigger t) { return t == Trigger::ListItemAdded || t == Trigger::ListItemMoved || t == Trigger::ListItemDone; }

    /** @return Whether someone did what set it off, who can be answered. */
    inline bool hasUser(Trigger t) { return isUsed(t) || listens(t); }

    /** @return Whether it happened in a channel. */
    inline bool hasPlace(Trigger t) { return t == Trigger::Command || t == Trigger::MessageAction || listens(t); }

    /** @return Whether a message is what it is about. */
    inline bool hasMessage(Trigger t) { return t == Trigger::MessageAction || listens(t); }

    /** @brief Names things by id, for sentences about a reflex. */
    struct Names {
        std::function<QString(quint64)> channel;   ///< "#general"
        std::function<QString(quint64)> role;      ///< "Newcomer"
        std::function<QString(quint64)> member;    ///< "Ren"
    };

    /** @return What a reflex does in a line, from its summary: "When a member joins → post in #welcome, give Newcomer". */
    QString summaryLine(const QJsonObject& summary, const Names& names);

    /** @return Why it is paused, for its chip; empty when it is not. */
    QString pauseText(const QJsonObject& summary, const Names& names);

    /** @return Whether its pause is the kind that ends on its own (amber), rather than until saved again (red). */
    bool pauseEndsByItself(const QJsonObject& summary);

    /** @return What a refused save means, in words. */
    QString saveErrorText(const QString& error, const QJsonObject& details, const Names& names);

    /** @return A moment relative to now, as the list says when one last ran. */
    QString whenText(qint64 ms);

    /** @brief A value a message can hold, as the editor offers it. */
    struct ValueInfo {
        QString key;       ///< As the template writes it, without braces: "member.mention", "channel:42".
        QString label;     ///< As the chip says it: "Member · mention".
        QString example;   ///< As the values panel says it beside the chip.
    };

    /** @return The values a reflex set off by @p trigger can use, by group heading; @p formQuestions the most its forms ask, -1 for none. */
    QVector<QPair<QString, QVector<ValueInfo>>> valueGroups(Trigger trigger, const QVector<OptionInfo>& options = {},
                                                            const QVector<SavedValueInfo>& saved = {}, int formQuestions = -1,
                                                            bool presser = false, bool madeChannel = false);

    /** @return A value's chip label, its format after it; a channel by its name. */
    QString valueLabel(const QString& key, const Names& names);

    /** @return A format's name, as a chip shows it after the value: "UPPER", "1st". */
    QString formatLabel(const QString& format);

    /** @return When a schedule runs, in words: "Every weekday at 09:30". */
    QString scheduleText(const QJsonObject& trigger);

    /** @return A step's place, as a test or a history says it: "Step 4 · then 1". */
    QString stepPlace(const QJsonArray& path);

    /** @return What a dry run says a line did, in words. */
    QString testLineText(const QJsonObject& line, const Names& names);

    /** @return Why a run failed, was skipped or stopped, in words. */
    QString runReasonText(const QString& reason, const QJsonObject& args, const Names& names);

    /** @return What changed in a version, in words. */
    QString changesText(const QJsonArray& changes);

    /** @return Why a command or an action was refused, in words; @p option the option it is about. */
    QString useErrorText(const QString& error, const QString& option, int retryAfterSeconds);

    /** @brief A value's chip as a picture, a little smaller than @p font; @p inText puts its label on a text line's baseline, else mid-picture. */
    QPixmap valueChip(const QString& label, const QFont& font, qreal ratio, bool inText = false);
}
