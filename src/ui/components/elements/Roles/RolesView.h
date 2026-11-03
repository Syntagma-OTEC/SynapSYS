/**
 * @file RolesView.h
 * @brief A Roles channel: its groups of roles, each a tile a member picks or drops.
 * @author SashexSRB
 *
 * Holds no messages. Each group says how many of its roles a member may hold
 * and how many they hold now; each tile shows a role's colour, name, a line
 * about it and how many hold it, ticked when the reader does. A click asks
 * the server; the tile shows what it answers, never what was clicked alone.
 */
#pragma once

#include "src/model/RoleMenu.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QWidget>

class QGridLayout;
class QLabel;
class QVBoxLayout;

class RoleTile;

class RolesView : public QWidget {
    Q_OBJECT
public:
    /** @brief One role as its tile shows it. */
    struct Role {
        quint64 id = 0;
        QString name;
        quint32 color = 0;     ///< 0xRRGGBB; 0 for the theme's own.
        QString about;
        bool locked = false;   ///< Members may not pick it now: it was given more than everyday things.
    };

    /** @brief One group: its name, its rule and its roles. */
    struct Group {
        QString name;
        synapsys::model::rolemenu::Mode mode = synapsys::model::rolemenu::Mode::Many;
        int max = 0;
        QList<Role> roles;
    };

    /** @brief Why the reader may look but not pick. */
    enum class Held { No, Rules, TimedOut };

    explicit RolesView(QWidget* parent = nullptr);

    /** @brief Says the page is on its way. */
    void setLoading();

    /**
     * @brief Shows a page.
     * @param title Its heading; empty for "Pick your roles".
     * @param description What it says above its groups.
     * @param groups Its groups, in order.
     * @param counts How many hold each role.
     * @param held The roles the reader holds.
     * @param mayEdit Whether the reader may edit it: the empty page says how.
     * @param heldBack Why the reader may not pick, if they may not.
     */
    void setPage(const QString& title, const QString& description, const QList<Group>& groups, const QHash<quint64, int>& counts,
                 const QSet<quint64>& held, bool mayEdit, Held heldBack);

    /** @brief New counts for some roles, as a pick somewhere changed them. */
    void setCounts(const QHash<quint64, int>& counts);

    /** @brief The roles the reader holds now. */
    void setHeld(const QSet<quint64>& held);

    /** @brief Whether a pick is on its way: tiles wait for the answer. */
    void setWaiting(bool waiting);

signals:
    /** @brief A tile was clicked: pick the role, or drop it. */
    void pickRequested(quint64 roleId, bool on);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    /** @brief Builds the groups again from what is kept. */
    void rebuild();

    /** @brief Puts each group's tiles in as many columns as fit. */
    void placeTiles();

    /** @brief Each group's line on how many are held, and each tile's tick and count. */
    void refreshState();

    /** @brief The heading, the line under it and the note on why one may not pick, in the language now. */
    void retranslate();

    QLabel*      title_ = nullptr;
    QLabel*      intro_ = nullptr;
    QLabel*      note_ = nullptr;
    QLabel*      empty_ = nullptr;
    QVBoxLayout* groupsBox_ = nullptr;

    struct Shown {
        QLabel* status = nullptr;
        QGridLayout* grid = nullptr;
        QList<RoleTile*> tiles;
    };
    QList<Shown> shown_;

    QString pageTitle_;
    QString description_;
    QList<Group> groups_;
    QHash<quint64, int> counts_;
    QSet<quint64> held_;
    bool mayEdit_ = false;
    bool loading_ = false;
    bool waiting_ = false;
    Held heldBack_ = Held::No;
    int columns_ = 0;
};
