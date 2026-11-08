/**
 * @file ReflexEditor.h
 * @brief One reflex, made or changed: what sets it off, when it may run, and its steps in order.
 * @author SashexSRB
 *
 * Built from blocks picked in menus, as sentences: "Post a message in
 * #welcome", "Give Newcomer to the member for 1 day". A message is written
 * with values as chips, picked from the panel beside the steps. A command or
 * an action says who may use it; an If step holds steps of its own. What it
 * saves is checked again by the server, against what the one saving it may do.
 */
#pragma once

#include "ReflexParts.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QVector>
#include <QWidget>

class QBoxLayout;
class QComboBox;
class QDateEdit;
class QFrame;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QToolButton;
class QScrollArea;
class QSpinBox;
class QTimeEdit;
class QTimer;
class QVBoxLayout;
class ReflexValueEdit;
class ToggleSwitch;

class FlowRow;

namespace synapsys::controller { class ReflexController; }
namespace synapsys::ui::reflexes { class EventPicker; }
namespace synapsys::session { class ClientSession; }

class ReflexEditor : public QWidget {
    Q_OBJECT
public:
    explicit ReflexEditor(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /**
     * @brief The channels it can name.
     * @param post Shown as their messages: where it may post.
     * @param chat With a composer: where a command can be used.
     */
    void setChannels(const QVector<QPair<QString, quint64>>& post, const QVector<QPair<QString, quint64>>& chat);

    /** @brief Calendars, lists and forums: where its steps can make an event, an item or a post. */
    void setCategories(const QVector<QPair<QString, quint64>>& categories) { ctx_.categories = categories; }

    void setOtherChannels(const QVector<QPair<QString, quint64>>& calendars, const QVector<QPair<QString, quint64>>& lists,
                          const QVector<QPair<QString, quint64>>& forums, const QVector<QPair<QString, quint64>>& rolesPages = {},
                          const QVector<QPair<QString, quint64>>& announcements = {});

    /** @brief How channels, roles and members are named. */
    void setNames(const synapsys::ui::reflexes::Names& names) { ctx_.names = names; }

    /** @brief Roles and channels changed while it was open: every picker offers them now, keeping what it had. */
    void refreshLists();

    /** @brief Where a post's pictures and videos are uploaded; without it, none are offered. */
    void setController(synapsys::controller::ReflexController* controller);

    /** @brief The saved values steps and messages can use. */
    void setSavedValues(const QVector<synapsys::ui::reflexes::SavedValueInfo>& values) { ctx_.saved = values; }

    /** @return What is shown, as a definition: for a test, saved or not. */
    QJsonObject currentDefinition() const { return definition(); }

    /** @return The name shown, for the pages beside the editor. */
    QString currentName() const;

    /** @return The notes for other admins; saved with the next save. */
    QString notes() const { return notes_; }
    void setNotes(const QString& notes);

    /**
     * @brief Opens a reflex there is.
     * @param id Its id.
     * @param definition All of it, as the server sent it.
     * @param summary Its state: on, persona, picture, saver.
     */
    void openReflex(const QString& id, const QJsonObject& definition, const QJsonObject& summary);

    /** @brief Shows another definition of the one open, unsaved: an old version to look at or change. */
    void showDefinition(const QJsonObject& definition);

    /** @brief Opens a new one, switched off, from a template or from scratch. */
    void openNew(const QJsonObject& definition);

    /** @return The reflex open; empty for a new one. */
    QString reflexId() const { return id_; }

    /** @return Whether something was changed and not saved. */
    bool dirty() const;

    /** @return Whether it waits for its own save's answer: another's save is none of its business. */
    bool busy() const { return busy_; }

    /** @brief It was saved under @p id: what is shown is now what is kept. */
    void saved(const QString& id);

    /** @brief The save was refused; says why. */
    void saveFailed(const QString& reason);

    /** @brief The connection ended: a save on its way gets no answer, so Save is let go again. */
    void onConnectionEnded();

signals:
    void backRequested();

    /**
     * @param picture A PNG as base64, "" for the standard one; a null QString keeps it.
     * @param confirmEveryone The saver agreed that anyone may use it though it hands out roles.
     */
    void saveRequested(const QString& id, const QJsonObject& definition, bool enabled, const QString& picture, bool confirmEveryone);

    void deleteRequested(const QString& id);

    /** @brief Test and history, for what is shown now. */
    void testRequested();

    /** @brief Notes and versions. */
    void versionsRequested();

protected:
    /** @brief One part under another instead of beside it, for the width there is. */
    void resizeEvent(QResizeEvent* event) override;

    /** @brief WHEN and ONLY IF follow the width of the column they are in. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief The header, the cards, the values and the footer: side by side, or stacked when narrow. */
    void fitToWidth();

    /** @brief WHEN beside ONLY IF while the column has room for both, one over the other otherwise. */
    void fitTopCards();

    void buildHeader(QVBoxLayout* page);
    QWidget* buildWhen();
    QWidget* buildCommand(QWidget* parent);
    QWidget* buildAction(QWidget* parent);
    QWidget* buildUse(QWidget* parent);
    QWidget* buildSchedule(QWidget* parent);
    QWidget* buildListen(QWidget* parent);
    QWidget* buildProtect(QWidget* parent);
    QWidget* buildSoon(QWidget* parent);
    QWidget* buildOnlyIf();
    QWidget* buildValues();
    void buildFooter(QVBoxLayout* page);

    /** @brief Shows a definition, with its state. */
    void load(const QJsonObject& definition, bool enabled, const QString& personaPicture);

    /** @return What is shown, as a definition. */
    QJsonObject definition() const;

    /** @return The trigger kind as saved: an action is on messages or on members. */
    QString triggerKind() const;

    /** @brief A condition's row in ONLY IF, with an X. */
    void addCondition(const QJsonObject& condition);

    /** @return The conditions as shown. */
    QJsonArray conditions() const;

    /** @brief Shows what fits what sets it off, and tells every part. */
    void refreshWhen();

    /** @brief The columns a list item trigger may name, of its one list; none with no list or several. */
    void refreshItemColumns();

    /** @brief The values panel, for what sets it off and its options. */
    void refreshValues();

    /** @return The most questions its forms ask (-1 for none), and whether it has buttons. */
    QPair<int, bool> stepsAsk() const;

    /** @return Whether a Create channel step is among the steps: what it makes then has values. */
    bool stepsMake() const;

    /** @return Whether a button anyone may press gives or takes roles, or moderates: asked before saving. */
    bool anyonePresses() const;
    QPair<int, bool> valuesShown_{ -1, false };
    bool valuesMade_ = false;

    /** @brief Runs the check edited() asks for once typing pauses; made on first use. */
    QTimer* valuesCheck_ = nullptr;

    /** @brief The footer's line, the step count, and the warning about borrowed permissions. */
    void refreshFooter();

    /** @brief The name and picture it posts under, in the header. */
    void refreshPersona();

    /** @brief Something changed: the error goes, the counts follow. */
    void edited();

    /** @brief Puts a value in the message box written in last. */
    void insertValue(const QString& key);

    /** @return The state that would be saved, for telling whether anything changed. */
    QByteArray snapshot() const;

    synapsys::ui::reflexes::EditorContext ctx_;

    QString id_;
    QString saver_;
    QString persona_;
    QString pictureShown_;         ///< base64 shown in the header; empty for the standard one.
    QString pictureToSave_;        ///< null while unchanged.
    QByteArray loaded_;
    QJsonObject loadedDefinition_;

    /** @brief The last save sent: what it held is what is saved when it is answered. */
    struct Sent {
        QJsonObject definition;
        bool enabled = false;
        QString picture;
        QByteArray snapshot;
    };
    Sent sent_;
    bool loadedEnabled_ = false;
    bool loading_ = false;

    QLineEdit* name_ = nullptr;
    ToggleSwitch* enabled_ = nullptr;
    QLabel* personaPicture_ = nullptr;
    QLabel* personaName_ = nullptr;

    QBoxLayout* topCards_ = nullptr;
    QWidget* whenCard_ = nullptr;
    QWidget* onlyIfCard_ = nullptr;
    QScrollArea* stepsScroll_ = nullptr;
    bool cardsStacked_ = false;   ///< What is used says more: its card over ONLY IF, at any width.

    /** @brief Rows that stack when the editor is narrow, and the values panel that then follows the steps. */
    QBoxLayout* headerRow_ = nullptr;
    FlowRow* carried_ = nullptr; ///< What its posts carry and the two buttons: at the right beside the name, at the left under it.
    QBoxLayout* bodyRow_ = nullptr;
    QVBoxLayout* stepsColumn_ = nullptr; ///< The cards and steps in the scroll; the values panel at its end when narrow.
    QBoxLayout* footerRow_ = nullptr;
    QWidget* valuesPanel_ = nullptr;
    bool narrow_ = false;
    QLabel* whenLabel_ = nullptr;
    QLabel* whenHint_ = nullptr;
    QComboBox* trigger_ = nullptr;
    QComboBox* triggerRole_ = nullptr;
    QComboBox* cooldown_ = nullptr;
    QComboBox* cooldownLength_ = nullptr;

    QWidget* commandBox_ = nullptr;
    QLineEdit* command_ = nullptr;
    QLineEdit* description_ = nullptr;
    synapsys::ui::reflexes::OptionsTable* options_ = nullptr;

    QWidget* actionBox_ = nullptr;
    QLineEdit* label_ = nullptr;
    QPushButton* onMessages_ = nullptr;
    QPushButton* onMembers_ = nullptr;

    /** @brief The action's icon in the menu: a button showing it, and the grid it is picked from. */
    QToolButton* icon_ = nullptr;
    QWidget* icons_ = nullptr;
    QString iconName_ = QStringLiteral("bolt");

    /** @brief Shows @p name on the icon button and marks it in the grid; anything not on the list is the bolt. */
    void showIcon(const QString& name);

    QWidget* scheduleBox_ = nullptr;
    QComboBox* every_ = nullptr;
    QTimeEdit* time_ = nullptr;
    QWidget* weekdays_ = nullptr;
    QVector<QPushButton*> dayButtons_;
    QSpinBox* monthDay_ = nullptr;
    QDateEdit* date_ = nullptr;
    QComboBox* zone_ = nullptr;

    QWidget* protectBox_ = nullptr;
    QSpinBox* protectCount_ = nullptr;
    QSpinBox* protectSeconds_ = nullptr;
    QComboBox* protectScope_ = nullptr;
    QComboBox* protectAge_ = nullptr;

    QWidget* soonBox_ = nullptr;
    QComboBox* soonLead_ = nullptr;
    synapsys::ui::reflexes::RoleSelect* soonIn_ = nullptr;
    synapsys::ui::reflexes::RoleSelect* pickIn_ = nullptr;   ///< A pick's Roles channels; none for every one.
    synapsys::ui::reflexes::RoleSelect* itemIn_ = nullptr;   ///< A list item trigger's lists; none for every one.
    synapsys::ui::reflexes::RoleSelect* postIn_ = nullptr;   ///< A post's announcement channels; none for every one.
    QComboBox* itemColumn_ = nullptr;                        ///< A moved item's column; "" for any.
    QString wantedColumn_;                                   ///< The column saved, until the list's columns are known.
    synapsys::ui::reflexes::IdPills* soonEvents_ = nullptr;
    synapsys::ui::reflexes::EventPicker* eventPicker_ = nullptr;

    /** @brief An event as the editor knows it, from the lists and look-ups the server answered. */
    struct KnownEvent {
        QString title;      ///< Plain; empty when it could not be read.
        QString when;       ///< "Mon 4 Nov, 18:00", or "Weekly from Mon 4 Nov".
        QString shortWhen;  ///< For its pill: the day, or how often.
        quint64 calendar = 0;
    };

    /** @brief Asks the calendars the trigger watches for their events, one after the other; @p ids only for names. */
    void askEvents(bool byIds, const QVector<quint64>& ids);
    void askNextEvents();
    void onEventsReceived(quint64 calendar, bool byIds, const QJsonArray& events, bool more, const QVector<quint64>& missing);
    /** @brief Lists the calendars' events afresh, and shows the picker when the last has answered. */
    void openEventPicker(const QRect& anchor, const QVector<quint64>& already);
    void showEventPicker(const QRect& anchor, const QVector<quint64>& already);
    QString eventName(quint64 id) const;

    QHash<quint64, KnownEvent> events_;            ///< Every event named so far, by id.
    QHash<quint64, QVector<quint64>> listed_;      ///< Each calendar's events as last listed, in order.
    QSet<quint64> listedMore_;                     ///< Calendars that hold more than were listed.
    QVector<quint64> eventsQueue_;                 ///< Calendars still to ask.
    QVector<quint64> eventsAsking_;                ///< The ids a look-up asks after.
    quint64 eventsPending_ = 0;                    ///< The calendar whose answer is awaited; 0 for none.
    bool eventsByIds_ = false;
    bool eventsNamed_ = false;                     ///< A look-up by id has come to its end: an id still unknown is gone.
    bool eventPickWanted_ = false;                 ///< The picker opens when the listing is done.
    QRect eventPickAnchor_;

    QWidget* listenBox_ = nullptr;
    synapsys::ui::reflexes::RoleSelect* listenIn_ = nullptr;
    QWidget* wordsRow_ = nullptr;
    QWidget* matchRow_ = nullptr;
    QLineEdit* words_ = nullptr;
    QComboBox* match_ = nullptr;
    QWidget* emojiRow_ = nullptr;
    QLineEdit* emoji_ = nullptr;

    QString notes_;
    QPushButton* versionsButton_ = nullptr;

    QWidget* useBox_ = nullptr;
    synapsys::ui::reflexes::RoleSelect* roles_ = nullptr;
    QLabel* rolesHint_ = nullptr;
    QWidget* whereRow_ = nullptr;
    synapsys::ui::reflexes::RoleSelect* where_ = nullptr;
    QComboBox* useCooldown_ = nullptr;
    QLabel* warning_ = nullptr;

    QVBoxLayout* conditionsLayout_ = nullptr;
    QVector<QPair<QWidget*, synapsys::ui::reflexes::ConditionRow*>> conditions_;
    QPushButton* addCondition_ = nullptr;

    synapsys::ui::reflexes::StepList* steps_ = nullptr;
    QPushButton* addStep_ = nullptr;
    QWidget* valuesHolder_ = nullptr;
    QPointer<ReflexValueEdit> lastText_;
    QLabel* footerLine_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* delete_ = nullptr;
    QPushButton* discard_ = nullptr;
    QPushButton* save_ = nullptr;
    bool busy_ = false;
};
