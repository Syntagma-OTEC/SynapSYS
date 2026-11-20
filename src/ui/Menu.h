/**
 * @file Menu.h
 * @brief The right-click menus' look: an icon per entry, shortcut hints, and dangerous entries in red.
 * @author SashexSRB
 *
 * The icons are the client's own, from assets/icons (see Icons.h), and
 * recoloured by the theme every time they are painted. A reflex action picks
 * one of them by name, so nothing anyone uploads ever reaches a menu.
 */

#pragma once

#include "Icons.h"

#include <QIcon>
#include <QMenu>
#include <QString>
#include <QStringList>
#include <QStringView>

class QSlider;

namespace synapsys::ui {

    /**
     * @brief One of the client's own menu icons.
     * @param name Its name, e.g. "reply"; see Icons.h.
     * @param tone How it is coloured.
     * @return The icon; a null one for a name not in the table.
     */
    QIcon menuIcon(QStringView name, IconTone tone = IconTone::Normal);

    /** @return The 24 names a reflex action may pick, in the picker's order; the server keeps the same list. */
    const QStringList& reflexIcons();

    /**
     * @brief The icon a reflex action is drawn with.
     * @param name What the server sent; anything not in reflexIcons() is the bolt.
     * @return The name to draw.
     */
    QString reflexIcon(const QString& name);

    /**
     * @brief A menu entry's text with a shortcut shown beside it.
     *
     * Only shown: the key is not bound by the menu, so Esc still closes it.
     *
     * @param text The entry's text.
     * @param hint The keys, as the shortcuts sheet names them; empty for none.
     * @return The text to give the action.
     */
    QString withHint(const QString& text, const QString& hint);

    /**
     * @class Menu
     * @brief A QMenu that draws an entry marked dangerous in the theme's danger colour.
     *
     * Wider than Qt's own and with room for the icon on every row, which the
     * stylesheet sets for every menu; this class adds the red, and keeps a
     * long label from making the menu wider than kMaxWidth.
     *
     * The stylesheet colours an entry's text from its rule alone, so a
     * dangerous entry is drawn as an exclusive checkable one, never checked:
     * synapsys--ui--Menu::item:exclusive is the red rule. No menu here has
     * real exclusive entries, and an entry with an icon draws no indicator.
     */
    class Menu : public QMenu {
        Q_OBJECT

    public:
        /** @brief Widest a menu grows for a long label and its hint. */
        static constexpr int kMaxWidth = 360;

        /**
         * @brief Builds the menu.
         * @param parent Parent widget.
         */
        explicit Menu(QWidget* parent = nullptr);

        /**
         * @brief Marks an entry as one that destroys something: red, and its icon too.
         *
         * Such entries go last, after a separator.
         *
         * @param action The entry.
         * @param icon Its icon's name.
         * @return The same action, to chain.
         */
        static QAction* markDanger(QAction* action, QStringView icon);

        /**
         * @brief Elides a label someone wrote to the width a menu entry has.
         * @param menu The menu it goes into, for its font.
         * @param text The label, already plain.
         * @return It, shortened with an ellipsis where it would not fit.
         */
        static QString fitted(const QMenu& menu, const QString& text);

        /**
         * @brief Starts a part of a menu with a small heading, as "REFLEXES".
         * @param menu The menu.
         * @param text The heading.
         */
        static void addHeading(QMenu& menu, const QString& text);

        /** @brief Adds a volume row: its words, the percent and a slider in percent. */
        static QSlider* addVolume(QMenu& menu, const QString& words, double now, double most);

    protected:
        /** @brief Marks a dangerous entry for the stylesheet's red rule. */
        void initStyleOption(QStyleOptionMenuItem* option, const QAction* action) const override;

        /** @brief The entries as the style draws them, then each one's hint, smaller and fainter than its words. */
        void paintEvent(QPaintEvent* event) override;

    private:
        /** @brief While painting: the style draws the words without the hint, which paintEvent() adds. */
        bool painting_ = false;
    };
}
