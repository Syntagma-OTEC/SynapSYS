/**
 * @file RolePill.h
 * @brief One role as a member card shows it, and a divider's heading over a group of them.
 * @author SashexSRB
 *
 * A dot of the role's colour and its name on a quiet rounded chip, with an
 * X to take it away when the viewer may. Used on member cards, on the
 * server settings' Members page and in the roles settings' preview of a
 * divider, so all of them look the same.
 */

#pragma once

#include <QColor>
#include <QWidget>

#include <functional>

class QPainter;

/**
 * @class RolePill
 * @brief A role's chip, removable or not.
 */
class RolePill : public QWidget {
    Q_OBJECT
public:
    /** @brief The widest a chip grows: a card's width, less its padding. */
    static constexpr int kMaxWidth = 272;

    /**
     * @brief Builds a chip.
     * @param name The role's name, shown as plain text.
     * @param colour Its colour; invalid for one of its own.
     * @param remove What its X does; empty for no X.
     * @param parent Parent widget.
     */
    RolePill(const QString& name, const QColor& colour, std::function<void()> remove, QWidget* parent);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

    /**
     * @brief A line the tooltip adds under the name: why there is no X, say.
     * @param note The app's own words; empty for none.
     */
    void setNote(const QString& note) { note_ = note; }

    /**
     * @brief What the X's tooltip says, for a chip that is not a member's role.
     * @param tip The app's own words; empty for the standard "Remove role".
     */
    void setRemoveTip(const QString& tip) { removeTip_ = tip; }

    /**
     * @brief A divider's heading: its name in small capitals, then a line to the edge.
     * @param name The divider's name, shown as plain text.
     * @param parent Parent widget.
     * @return The heading, owned by @p parent.
     */
    static QWidget* dividerHeading(const QString& name, QWidget* parent);

    /**
     * @brief How large a chip without an X is for @p name, so lists and posts can draw one too.
     * @param name The role's name.
     * @param font The font it is written in.
     * @return Its size, at most kMaxWidth wide.
     */
    static QSize chipSize(const QString& name, const QFont& font);

    /**
     * @brief Paints a chip as a member card shows it: the dot of the role's colour and its name.
     * @param painter Where.
     * @param rect The chip's box; the name is cut to fit it.
     * @param name The role's name, drawn as plain text.
     * @param colour The role's colour; invalid for one of its own.
     * @param font The font the name is written in.
     * @param text The text colour of whatever it sits on.
     * @param end Room kept at the right end, for an X; 0 for none.
     */
    static void paintChip(QPainter* painter, const QRectF& rect, const QString& name, const QColor& colour,
                          const QFont& font, const QColor& text, int end = 0);

protected:
    /** @brief Shows the name, or what the X does, whichever the pointer is over. */
    bool event(QEvent* event) override;

    /** @brief Measures again once the theme's font lands. */
    void changeEvent(QEvent* event) override;

    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    static constexpr int kDotSize = 10;
    static constexpr int kCross   = 16;

    /** @return Where the X is drawn. */
    QRectF crossRect() const;

    /** @return Whether a point is on the X, with a little room around it. */
    bool overCross(const QPoint& at) const;

    QString name_;
    QString note_;
    QString removeTip_;
    QColor colour_;
    std::function<void()> remove_;
    bool hovered_ = false;
};
