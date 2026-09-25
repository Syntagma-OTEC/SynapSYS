/**
 * @file DynQTextEdit.h
 * @brief The message composer: grows with its content and handles emoji input.
 * @author SashexSRB
 */

#pragma once

#include <QTextEdit>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QLabel>
#include <QPushButton>
#include <QTextCursor>

class EmojiPicker;

/**
 * @class DynQTextEdit
 * @brief A text edit that resizes to its content and expands `:shortcodes:`.
 */
class DynQTextEdit : public QTextEdit {
    Q_OBJECT

public:
    /**
     * @brief Builds the composer with its emoji button and edit banner.
     * @param parent Parent widget.
     */
    explicit DynQTextEdit(QWidget* parent = nullptr);

    /**
     * @brief Inserts an emoji at the cursor, enlarged relative to the text.
     *
     * Restores normal formatting afterwards, so what is typed next is not
     * enlarged too.
     *
     * @param glyph The Unicode character or characters to insert.
     */
    void insertEmoji(const QString &glyph);

    /**
     * @brief Shows or hides the "editing a message" banner.
     * @param visible true to show it and reserve its space.
     */
    void setEditingIndicatorVisible(bool visible);

signals:
    /** @brief Return was pressed without a modifier, meaning send. */
    void enterPressed();

    /** @brief The composer changed height, so the layout should follow. */
    void geometryAdjusted();

    /**
     * @brief The emoji button was clicked.
     * @param anchor The button, so the picker can be positioned against it.
     */
    void emojiButtonClicked(QWidget* anchor);

    /** @brief Escape was pressed, meaning cancel an in-progress edit. */
    void escapePressed();

protected:
    /**
     * @brief Turns Return and Escape into signals, and passes the rest on.
     * @param e The key event.
     */
    void keyPressEvent(QKeyEvent* e) override;

    /**
     * @brief Repositions the emoji button and the banner.
     * @param e The resize event.
     */
    void resizeEvent(QResizeEvent* e) override;

    /**
     * @brief The height the current content needs.
     * @return The suggested size.
     */
    QSize sizeHint() const override;

    /**
     * @brief The smallest height the composer may shrink to.
     * @return The minimum size.
     */
    QSize minimumSizeHint() const override;

private slots:
    /**
     * @brief Replaces a completed `:shortcode:` before the cursor with its emoji.
     */
    void checkForShortcodeCompletion();

private:
    /**
     * @brief Inserts an emoji at a given cursor position.
     * @param cursor Where to insert it.
     * @param glyph The Unicode character or characters to insert.
     */
    void insertEmojiAt(QTextCursor cursor, const QString &glyph);

    /**
     * @brief The formatting ordinary typed text uses.
     * @return The character format to restore after an emoji.
     */
    QTextCharFormat normalCharFormat() const;

    /** @brief The button that opens the emoji picker. */
    QPushButton* emojiButton = nullptr;

    /** @brief The emoji picker, created on first use. */
    EmojiPicker* emojiPicker = nullptr;

    /** @brief The "editing a message" banner above the input. */
    QLabel* editBanner = nullptr;

    /**
     * @brief Whether an edit is in progress.
     *
     * Tracked rather than read back from the banner: a child of a widget that
     * has not been shown yet reports itself invisible, so asking the banner
     * gives the wrong answer during construction.
     */
    bool editing_ = false;

    /** @brief Height reserved for the edit banner, in pixels. */
    static constexpr int kEditBannerHeight = 22;

    /** @brief Breathing room between the emoji button and the right-hand edge. */
    static constexpr int kEmojiGap = 4;

    /** @brief The box's height before any text makes it grow. */
    static constexpr int kCollapsedHeight = 48;

    /**
     * @brief Places the emoji button and banner, and reserves room for them.
     *
     * The right-hand viewport margin is what stops text wrapping underneath the
     * button, so the two have to be set together or they drift apart.
     */
    void layoutOverlays();

    /** @brief Guards against re-entrant textChanged firing during our own edits. */
    bool suppressShortcodeCheck = false;
};