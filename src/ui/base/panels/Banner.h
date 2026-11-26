/**
 * @file Banner.h
 * @brief A banner over a conversation: an icon, the words, its buttons, drawn in one of four tones.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>

class QHBoxLayout;
class QLabel;
class QPushButton;

namespace synapsys::ui {

    /** @brief A banner's or a chip's look: its ground, edge, words and icon colors (the "tone" style property). */
    enum class Tone { Quiet, Info, Warning, Danger, Success };

    /** @return @p tone's name in the style sheet. */
    inline const char* toneName(Tone tone) {
        constexpr const char* kNames[] = { "quiet", "info", "warning", "danger", "success" };
        return kNames[static_cast<int>(tone)];
    }

    /** @brief The banner skeleton; whoever shows it sets its look, words and buttons. */
    class Banner : public QFrame {
        Q_OBJECT

    public:
        /** @brief Named @p objectName, hidden. */
        explicit Banner(const QString& objectName, QWidget* parent = nullptr);

        /** @brief The tone's look and @p icon in its color, @p iconSize px; re-tinted with the theme. */
        void setLook(Tone tone, QStringView icon, int iconSize = 18);

        /** @brief Plain words, wrapping; an empty @p title hides the title line. */
        void setWords(const QString& title, const QString& text);

        /** @brief A button after the words and the buttons before it, of the @p kind class. */
        QPushButton* addButton(const char* kind = "secondary");

        /** @brief The cross at the end, tipped @p tip. */
        QPushButton* addDismiss(const QString& tip);

        /** @return The words under the title. */
        QString text() const;

    private:
        void paintIcon();

        QHBoxLayout* row_ = nullptr;
        QLabel* icon_ = nullptr;
        QLabel* title_ = nullptr;
        QLabel* text_ = nullptr;
        Tone tone_ = Tone::Quiet;
        QString iconName_;
        int iconSize_ = 18;
    };
}
