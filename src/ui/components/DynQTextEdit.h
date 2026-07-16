#pragma once

#include <QTextEdit>
#include <QKeyEvent>
#include <QResizeEvent>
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

    signals:
        void enterPressed();
    void geometryAdjusted();
    void emojiButtonClicked(QWidget* anchor);

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    QSize sizeHint() const override;

private slots:
    /**
     * @brief Checks whether the text immediately before the cursor ends in a
     * completed :shortcode: pattern, and if so, replaces it with the matching
     * emoji glyph.
     */
    void checkForShortcodeCompletion();

private:
    void insertEmojiAt(QTextCursor cursor, const QString &glyph);

    QPushButton* emojiButton = nullptr;
    EmojiPicker* emojiPicker = nullptr;

    /** @brief Guards against re-entrant textChanged firing during our own edits. */
    bool suppressShortcodeCheck = false;
};