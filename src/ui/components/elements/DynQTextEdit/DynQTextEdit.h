#pragma once

#include <QTextEdit>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QLabel>
#include <QPushButton>
#include <QTextCursor>

class EmojiPicker;

class DynQTextEdit : public QTextEdit {
    Q_OBJECT

public:
    explicit DynQTextEdit(QWidget* parent = nullptr);

    /**
     * @brief Inserts an emoji glyph at the current cursor position, enlarged
     * relative to surrounding text, then restores normal formatting for
     * subsequently typed characters.
     * @param glyph The Unicode emoji character(s) to insert.
     */
    void insertEmoji(const QString &glyph);

    /**
     * @brief Shows or hides the "editing a message" banner at the top of
     * the input box, and reserves space for it via viewport margins.
     */
    void setEditingIndicatorVisible(bool visible);

signals:
    void enterPressed();
    void geometryAdjusted();
    void emojiButtonClicked(QWidget* anchor);
    void escapePressed();

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

private slots:
    /**
     * @brief Checks whether the text immediately before the cursor ends in a
     * completed :shortcode: pattern, and if so, replaces it with the matching
     * emoji glyph.
     */
    void checkForShortcodeCompletion();

private:
    void insertEmojiAt(QTextCursor cursor, const QString &glyph);

    QTextCharFormat normalCharFormat() const;

    QPushButton* emojiButton = nullptr;
    EmojiPicker* emojiPicker = nullptr;
    QLabel* editBanner = nullptr;

    static constexpr int kEditBannerHeight = 22;

    /** @brief Guards against re-entrant textChanged firing during our own edits. */
    bool suppressShortcodeCheck = false;
};