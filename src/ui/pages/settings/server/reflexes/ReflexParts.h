/**
 * @file ReflexParts.h
 * @brief The editor's building blocks: sentence pieces, pills, conditions, the words of a message, options.
 * @author SashexSRB
 */
#pragma once

#include "ReflexUi.h"
#include "src/model/NamedId.h"
#include "src/model/Role.h"

#include <QComboBox>
#include <QFrame>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QVector>
#include <QWidget>

#include <functional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class ReflexValueEdit;

namespace synapsys::controller { class ReflexController; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::ui::reflexes {

    /** @brief A picker's height: words and glyphs in a sentence take it too, so they line up with the pickers. */
    inline constexpr int kLineHeight = 28;

    /** @brief What the editor's parts know of the reflex around them. */
    struct EditorContext {
        QPointer<synapsys::session::ClientSession> session;
        Names names;
        model::NamedIds postChannels;   ///< Where it may post: channels shown as their messages.
        model::NamedIds chatChannels;   ///< Where a command can be used: channels with a composer.
        Trigger trigger = Trigger::Unknown;              ///< What sets it off.
        QVector<OptionInfo> options;                     ///< A command's options.
        QVector<SavedValueInfo> saved;                   ///< The saved values there are.
        model::NamedIds calendars;      ///< Calendars, lists and forums: where those steps make things.
        model::NamedIds lists;
        model::NamedIds forums;
        model::NamedIds categories;     ///< Where a Create channel step makes its channels.
        model::NamedIds rolesPages;     ///< Roles channels: where a pick sets it off.
        quint64 triggerList = 0;                         ///< The one list a list item trigger names; 0 for none or several.
        model::NamedIds announcements;  ///< Announcement channels: where a post going out sets it off.
        bool madeChannel = false;                        ///< A Create channel step is among the steps: what it made has values.
        bool inButton = false;                           ///< A button's steps: whoever pressed is the user; no buttons, waits or forms.
        bool again = false;                              ///< That button may be pressed again: nothing under it decides the post.
        int formQuestions = -1;                          ///< Questions of the forms it asks with, the most; -1 for none.

        QPointer<synapsys::controller::ReflexController> reflexes;   ///< Where a post's pictures go; null offers none.
        std::function<int()> stepCount;                  ///< Every step there is, nested ones too.
        std::function<int()> mediaCount;                 ///< Pictures and videos in every step, those uploading too.
        std::function<bool()> saving;                    ///< Whether a save is on its way to the server.
        std::function<void(ReflexValueEdit*)> textFocused;
        std::function<void()> changed;                   ///< Anything changed: the footer and the error follow.
    };

    // --- Small pieces a sentence is made of ---

    QLabel* word(const QString& text, QWidget* parent);
    QLabel* glyphLabel(Glyph g, QWidget* parent);

    /** @brief A row of words and pickers that wraps like a sentence, on the card's own colour. */
    QWidget* sentence(QWidget* parent);

    QComboBox* picker(QWidget* parent);

    /** @brief A small text button in a sentence: "+ Add a button". */
    QPushButton* linkButton(const QString& text, QWidget* parent);

    /** @brief Chooses the item of a combo holding @p data, else its first. */
    void chooseData(QComboBox* combo, const QVariant& data);

    /** @return The muted text colour glyphs are drawn in. */
    QColor mutedColour();

    /** @brief Fills a combo with the roles a reflex can hand on, the current one chosen; @everyone too when asked. */
    void fillRoles(QComboBox* combo, const EditorContext& ctx, quint64 chosen, bool everyone = false);

    /** @return The roles that can be held, highest first, for pills to offer; @everyone too when asked. */
    model::NamedIds holdableRoles(const EditorContext& ctx, bool everyone = false);

    /** @return Who something can be left to: the owner's role and every role that can be held; @everyone too when asked. */
    model::NamedIds whoRoles(const EditorContext& ctx, bool everyone = true);

    /** @brief Fills a combo with channels, the current one chosen. */
    void fillChannels(QComboBox* combo, const model::NamedIds& channels, quint64 chosen);

    /**
     * @brief Fills a combo with channels to post in, and with the places a run has: the channel it is in, and the one an
     *        earlier step made. A channel is "123"; a place is "@here" or "@new".
     * @param chosen A channel's id, or a place with its @.
     */
    void fillPostChannels(QComboBox* combo, const EditorContext& ctx, const model::NamedIds& channels, const QString& chosen);

    /** @brief Fills a combo with whom a step or a condition can be about: the member, who used it, member options. */
    void fillSubjects(QComboBox* combo, const EditorContext& ctx, const QString& chosen);

    /**
     * @brief Roles chosen from a dropdown: a box that says which, and opens a list of ticks that stays open while
     *        several are picked. It never makes its row wider than the room there is.
     */
    class RoleSelect : public QComboBox {
        Q_OBJECT
    public:
        /** @param offer The roles that can be ticked, by name and id, asked each time the list opens. */
        RoleSelect(std::function<model::NamedIds()> offer, std::function<QString(quint64)> nameOf,
                   QWidget* parent = nullptr);

        void setIds(const QVector<quint64>& ids);
        QVector<quint64> ids() const { return ids_; }

        /** @brief What it says while none is ticked: "Anyone", "Nobody else". */
        void setEmptyText(const QString& text);

        /** @brief The most that can be ticked; the rest are left unticked once it is reached. */
        void setMaxIds(int most);

        /** @brief What the list says when there is nothing to pick from: "No roles yet". */
        void setNothingToPickText(const QString& text) { nothing_ = text; }

        void showPopup() override;
        void hidePopup() override {}

    signals:
        void changed();

    private:
        /** @brief Says which are ticked, in the box. */
        void summarize();

        std::function<model::NamedIds()> offer_;
        std::function<QString(quint64)> nameOf_;
        QString emptyText_;
        QString nothing_;
        QVector<quint64> ids_;
        int most_ = 25;
    };

    /** @brief Ids as pills with an X each, and a + that opens the picker set with setCustomPicker(). */
    class IdPills : public QWidget {
        Q_OBJECT
    public:
        IdPills(std::function<QString(quint64)> nameOf, const QString& addLabel, QWidget* parent = nullptr);

        void setIds(const QVector<quint64>& ids);
        QVector<quint64> ids() const { return ids_; }

        /** @brief What it says while there are none: "Every channel". */
        void setEmptyText(const QString& text);

        /** @brief What + does: @p open gets the button's global rectangle and what is listed; picks go in with addId(). */
        void setCustomPicker(std::function<void(const QRect&, const QVector<quint64>&)> open);

        /** @brief Adds one id, unless it is listed or the list is full. */
        void addId(quint64 id);

        /** @brief Draws the pills again: a name is known now that was not. */
        void refresh();

    signals:
        void changed();

    private:
        void rebuild();

        /** @brief Rebuilds once the event loop is back, however many setters ran before it. */
        void scheduleRebuild();

        /** @brief A rebuild is queued and not yet done. */
        bool rebuildQueued_ = false;

        std::function<QString(quint64)> nameOf_;
        std::function<void(const QRect&, const QVector<quint64>&)> customPicker_;
        QString addLabel_;
        QString emptyText_;
        QVector<quint64> ids_;
    };

    /** @brief One condition, as a sentence: "the member has the role Pilots", "Option · times is at least 5". */
    class ConditionRow : public QWidget {
        Q_OBJECT
    public:
        ConditionRow(EditorContext* ctx, const QJsonObject& condition, QWidget* parent = nullptr);

        QJsonObject condition() const;

        /** @brief What sets the reflex off changed: who and what it can be about follow. */
        void refreshContext();

    signals:
        void changed();

    private:
        void rebuild(const QJsonObject& condition);

        EditorContext* ctx_;
        QWidget* line_ = nullptr;           ///< A FieldGrid, built again when the shape changes.
        QComboBox* about_ = nullptr;        ///< A subject, "a value", or "the channel".
        QComboBox* verb_ = nullptr;
        QComboBox* role_ = nullptr;
        QComboBox* age_ = nullptr;
        QComboBox* value_ = nullptr;
        QLineEdit* operand_ = nullptr;
        RoleSelect* channels_ = nullptr;
        bool building_ = false;
    };

    /** @brief What a post or a reply says: one message, or several to pick one of at random. */
    class WordsBox : public QWidget {
        Q_OBJECT
    public:
        WordsBox(EditorContext* ctx, const QJsonObject& step, QWidget* parent = nullptr);

        /** @brief Writes text or choices, and pings, into a step. */
        void write(QJsonObject& step) const;

        /** @brief The first of its boxes, for the values panel. */
        ReflexValueEdit* firstBox() const;

        /** @brief The choice between one text and several; a field of the card, put beside the box. */
        QComboBox* modeBox() const { return mode_; }

        /** @brief Who the words ping; a field of the card too. */
        QComboBox* pingsBox() const { return pings_; }

        /** @brief The small note at the right of the box's name, where its length is said. */
        void setCounter(QLabel* counter);

    signals:
        void changed();

    private:
        void addBox(const QString& text);
        void refresh();

        EditorContext* ctx_;
        QVBoxLayout* boxes_ = nullptr;
        QVector<ReflexValueEdit*> edits_;
        QComboBox* mode_ = nullptr;
        QComboBox* pings_ = nullptr;
        QLabel* counter_ = nullptr;
        QPushButton* another_ = nullptr;
    };

    /** @brief A command's options: a row each with its name, type, rule and whether it must be filled in. */
    class OptionsTable : public QFrame {
        Q_OBJECT
    public:
        explicit OptionsTable(QWidget* parent = nullptr);

        void setOptions(const QJsonArray& options);
        QJsonArray options() const;

        /** @return Names and types, for the values panel and the subjects. */
        QVector<OptionInfo> infos() const;

    signals:
        void changed();

    private:
        struct Row {
            QWidget* row = nullptr;
            QLineEdit* name = nullptr;
            QComboBox* type = nullptr;
            class FieldGrid* grid = nullptr;   ///< The card's fields.
            QVector<QWidget*> ruleItems;       ///< What the type asks for, taken out and made again when it changes.
            QLineEdit* first = nullptr;     ///< Text: the longest; number: the least.
            QLineEdit* second = nullptr;    ///< Number: the most.
            QCheckBox* flag = nullptr;      ///< Member: not themselves.
            QCheckBox* required = nullptr;
        };

        void addRow(const QJsonObject& option);
        void buildRule(Row& row, const QJsonObject& option);
        QJsonObject optionOf(const Row& row) const;

        QVBoxLayout* rows_ = nullptr;
        QVector<Row> list_;
        QPushButton* add_ = nullptr;
    };

    class StepList;
}
