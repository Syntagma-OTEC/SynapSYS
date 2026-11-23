/**
 * @file PermissionParts.h
 * @brief The small painted parts the permission pages are built of: glyphs, dots, round buttons, boxes and labels.
 * @author SashexSRB
 *
 * Shared by the Permissions tab of Channels settings and the private box the
 * Create channel pop-up shows, so both look the same.
 */

#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QRect>
#include <QWidget>

class QFrame;
class QLabel;
class QPainter;

namespace synapsys::ui::permissions {

    // The wireframe's glyphs, drawn in one colour.
    inline constexpr const char* kLockPath = "M6 11h12v9H6Z M8.5 11V8a3.5 3.5 0 0 1 7 0v3";
    inline constexpr const char* kSyncPath = "M20 12a8 8 0 0 1-14 5.3 M4 12a8 8 0 0 1 14-5.3 M18 3v4h-4 M6 21v-4h4";
    inline constexpr const char* kWarnPath = "M12 8v5 M12 16.5v.5 M10.3 3.9 2.6 17.5A2 2 0 0 0 4.3 20.5h15.4a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0Z";
    inline constexpr const char* kCrossPath = "M6 6l12 12M18 6 6 18";
    inline constexpr const char* kPlusPath = "M12 5v14M5 12h14";
    inline constexpr const char* kTickPath = "M5 12.5l4.5 4.5L19 7";

    /**
     * @brief Marks a widget that paints all of itself.
     *
     * The theme fills plain widgets with the window's colour; one marked like
     * this is drawn straight on whatever it sits on, with no box behind it.
     */
    void paintsItself(QWidget* w);

    /** @return A colour of the theme by its role. */
    QColor colour(const char* role);

    /**
     * @brief A 24-unit stroked glyph, painted into a rectangle.
     *
     * Rendered once per glyph, colour and size into a pixmap, then drawn from
     * the cache: a page of switches repaints dozens of them on every hover.
     */
    void paintGlyph(QPainter* p, const QRectF& where, const char* path, const QColor& stroke, qreal width = 2.0);

    /** @brief A framed box, as the boxes of the tab are drawn. */
    QFrame* box(QWidget* parent, bool warning = false);

    /** @brief A label of the app's own words, with an object name for its style. */
    QLabel* label(const QString& text, const char* name, QWidget* parent, bool wrap = false);

    /** @return A widget's rectangle in global coordinates, to open a popup under. */
    QRect globalRect(const QWidget* w);

    /** @brief The dot before a name: round for a role, square for a member; painted, not styled. */
    class Dot : public QWidget {
    public:
        Dot(const QColor& colour, bool square, QWidget* parent);

    protected:
        void paintEvent(QPaintEvent*) override;

    private:
        QColor colour_;
        bool square_;
    };

    /** @brief A glyph on its own, the size of an icon. */
    class Glyph : public QWidget {
    public:
        Glyph(const char* path, const char* role, int size, QWidget* parent);

    protected:
        void paintEvent(QPaintEvent*) override;

    private:
        const char* path_;
        const char* role_;
    };

    /** @brief A small round button with a cross or a plus. */
    class RoundButton : public QAbstractButton {
    public:
        RoundButton(const char* path, int size, bool outlined, QWidget* parent);

    protected:
        void paintEvent(QPaintEvent*) override;

    private:
        const char* path_;
        bool outlined_;
    };
}
