/**
 * @file DynQTextEdit.h
 * @brief Custom QTextEdit with dynamic sizing and integrated emoji button.
 * @author SashexSRB
 *
 * DynQTextEdit extends QTextEdit to provide:
 * - Automatic vertical resizing based on content.
 * - An embedded emoji button that triggers an emoji picker.
 * - Enter key detection (without Shift) to emit a custom signal.
 */

#pragma once

#include <QTextEdit>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QPushButton>

class EmojiPicker;

/**
 * @class DynQTextEdit
 * @brief QTextEdit subclass with dynamic resizing and emoji support.
 *
 * This widget automatically adjusts its height to fit the content within a defined range,
 * provides a clickable emoji button to trigger an EmojiPicker, and emits signals when
 * the Enter key is pressed (for sending messages) or when geometry changes.
 */
class DynQTextEdit : public QTextEdit {
    Q_OBJECT

public:
    /**
     * @brief Constructs a DynQTextEdit.
     * @param parent Optional parent widget.
     */
    explicit DynQTextEdit(QWidget* parent = nullptr);

signals:
    /**
     * @brief Emitted when Enter is pressed without Shift (e.g., to send a message).
     */
    void enterPressed();

    /**
     * @brief Emitted when the widget's geometry changes due to content updates.
     */
    void geometryAdjusted();

    /**
     * @brief Emitted when the embedded emoji button is clicked.
     * @param anchor The widget (this DynQTextEdit) to which the emoji picker should attach.
     */
    void emojiButtonClicked(QWidget* anchor);

protected:
    /**
     * @brief Handles key press events to intercept Enter key for message sending.
     * @param e Pointer to the QKeyEvent.
     */
    void keyPressEvent(QKeyEvent* e) override;

    /**
     * @brief Handles resize events to reposition the emoji button.
     * @param e Pointer to the QResizeEvent.
     */
    void resizeEvent(QResizeEvent* e) override;

    /**
     * @brief Provides a dynamic size hint based on document content.
     * @return Suggested size of the widget.
     */
    QSize sizeHint() const override;

private:
    /** @brief Button to trigger emoji picker. */
    QPushButton* emojiButton = nullptr;

    /** @brief Optional pointer to emoji picker (managed externally). */
    EmojiPicker* emojiPicker = nullptr;
};
