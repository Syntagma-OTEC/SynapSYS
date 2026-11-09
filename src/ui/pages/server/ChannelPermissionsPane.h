/**
 * @file ChannelPermissionsPane.h
 * @brief The Permissions tab of a channel or category in the server settings.
 * @author SashexSRB
 *
 * Shows one set of overwrites as the Channels section holds it, unsaved
 * changes included, and says what the user asks to change; the section
 * decides, records it and shows the result here again. For a channel: whether
 * it follows its category, and the button to make it follow again; for a
 * category: which of its channels follow it. Then the private switch, who
 * may still see it, and every role and member the set says something about,
 * each with a deny, inherit and allow switch per permission.
 */

#pragma once

#include "src/model/ChannelType.h"
#include "src/model/Role.h"

#include <QColor>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QBoxLayout;
class QLabel;
class QScrollArea;
class QVBoxLayout;

/**
 * @class ChannelPermissionsPane
 * @brief Draws one target's overwrites and reports each change asked for.
 */
class ChannelPermissionsPane : public QWidget {
    Q_OBJECT
public:
    /** @brief A role or member as the pane lists it. */
    struct Subject {
        synapsys::model::Overwrite who; ///< The role or member; allow and deny unused.
        QString name;                   ///< As shown.
        QColor colour;                  ///< Its dot; invalid for the muted one.
        bool editable = false;          ///< Within the user's reach: a role below theirs, @everyone, a member they outrank.
    };

    /** @brief Everything the tab shows for one target. */
    struct View {
        bool category = false;                 ///< A category; a channel otherwise.
        QString targetName;                    ///< Its name, for the header over the switches.
        synapsys::model::ChannelType type = synapsys::model::ChannelType::Text; ///< A channel's kind.

        bool synced = true;                    ///< A channel follows its category.
        QString categoryName;                  ///< A channel's category.
        QStringList following;                 ///< A category's channels that follow it.
        QStringList ownSettings;               ///< A category's channels with settings of their own.

        bool canEdit = false;                  ///< The user may change permissions at all.
        bool madeByReflex = false;             ///< A reflex made this channel and sets its permissions, until it is taken over.
        bool canTakeOver = false;              ///< The user may take it over: Manage Channels.
        bool isPrivate = false;                ///< @everyone is denied View Channel in the set.
        QVector<Subject> access;               ///< Who is allowed View Channel, @everyone aside.
        QVector<Subject> subjects;             ///< @everyone, then everyone the set names or that was added.
        QVector<synapsys::model::Overwrite> set; ///< The set that applies.
        quint64 shown = 0;                     ///< The permissions offered here.
        quint64 grantable = 0;                 ///< The ones the user may change here.
    };

    /**
     * @brief Builds the tab, empty.
     * @param parent Parent widget.
     */
    explicit ChannelPermissionsPane(QWidget* parent = nullptr);

    /**
     * @brief Shows a target, or the same one again after a change.
     *
     * The subject picked on the left stays picked while it is still listed.
     *
     * @param view What to show.
     */
    void setView(const View& view);

    /**
     * @brief Picks a subject on the left, as if it had been clicked.
     * @param who The role or member.
     */
    void selectSubject(const synapsys::model::Overwrite& who);

    /** @return The subject picked on the left. */
    synapsys::model::Overwrite selectedSubject() const { return selected_; }

signals:
    /**
     * @brief One subject's entry should read like this from now on.
     * @param entry The subject with its new allow and deny; both zero to remove it.
     */
    void entryChanged(const synapsys::model::Overwrite& entry);

    /** @brief The channel should follow its category again. */
    void syncRequested();

    /** @brief The administrators take a reflex-made channel over, for good. */
    void takeOverRequested();

    /**
     * @brief The private switch was flipped.
     * @param on true to make it private.
     * @param anchor The switch, in global coordinates, to open the picker under.
     */
    void privateToggled(bool on, const QRect& anchor);

    /**
     * @brief Someone should no longer be allowed View Channel.
     * @param who The role or member.
     */
    void accessRemoved(const synapsys::model::Overwrite& who);

    /**
     * @brief The user wants to add roles or members.
     * @param forAccess true from "Add members or roles", to allow them View Channel; false from the "+".
     * @param anchor The button, in global coordinates.
     */
    void addRequested(bool forAccess, const QRect& anchor);

    /**
     * @brief A subject should leave the list, and its entry go.
     * @param who The role or member.
     */
    void removeRequested(const synapsys::model::Overwrite& who);

protected:
    /** @brief The subjects over the switches instead of beside them, for the width there is. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief What is shown. */
    View view_;

    /** @brief Too narrow for the subjects beside the switches: they go over them, as wide as the pane. */
    bool narrow_ = false;
    QPointer<QBoxLayout> advancedRow_;
    QPointer<QWidget> subjects_;

    /** @brief Puts the subjects beside the switches, or over them, as narrow_ says. */
    void fitAdvanced();

    /** @brief The subject picked on the left. */
    synapsys::model::Overwrite selected_;

    /** @brief Scrolls the page when the window is short. */
    QScrollArea* scroll_ = nullptr;

    /** @brief Builds the page for the view, in place of the last one. */
    void rebuild();

    /** @brief The box saying whether the channel follows its category, or which channels follow it. */
    QWidget* buildSyncBox(QWidget* parent);

    /** @brief The private switch and who may still see it. */
    QWidget* buildPrivateBox(QWidget* parent);

    /** @brief The subjects on the left and the switches for the picked one on the right. */
    QWidget* buildAdvanced(QWidget* parent);

    /** @return The subject picked, as the view lists it; the first one if it is gone. */
    Subject pickedSubject() const;
};
