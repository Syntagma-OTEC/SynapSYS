/**
 * @file SidePanel.h
 * @brief What a kind of channel shows beside it, in the members list's place: sections under headings.
 * @author SashexSRB
 *
 * An announcements channel's says who may post, how its posts notify and
 * which months they were in; a rules channel's, how the rules changed and how
 * many have agreed. The panel only lays the sections out; its controller
 * fills them.
 */

#pragma once

#include <QWidget>

class QVBoxLayout;

/**
 * @class SidePanel
 * @brief Headed sections in a scrolling card.
 */
class SidePanel : public QWidget {
    Q_OBJECT
public:
    explicit SidePanel(QWidget* parent = nullptr);

    /** @brief Takes every section away. */
    void clear();

    /**
     * @brief Adds a section at the end.
     * @param heading Its heading, already translated.
     * @return Where its content goes.
     */
    QVBoxLayout* addSection(const QString& heading);

private:
    QVBoxLayout* sections_ = nullptr;
};
