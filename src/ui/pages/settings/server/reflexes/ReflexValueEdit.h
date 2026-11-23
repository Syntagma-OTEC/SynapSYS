/**
 * @file ReflexValueEdit.h
 * @brief A reflex's message as it is written: words, with values as chips in them.
 * @author SashexSRB
 *
 * What it holds is a template, as the server reads it: `{member.mention}`
 * for a value, doubled braces for a brace itself. A value shows as a chip, one
 * character wide for the cursor, so it is moved, copied and deleted whole.
 * Anything pasted comes in as plain words: braces in it stay braces.
 */
#pragma once

#include "ReflexUi.h"

#include <QTextEdit>

class ReflexValueEdit : public QTextEdit {
    Q_OBJECT
public:
    explicit ReflexValueEdit(QWidget* parent = nullptr);

    /** @brief How values are named on their chips: channels by their names. */
    void setNames(const synapsys::ui::reflexes::Names& names) { names_ = names; }

    /** @brief Shows a template, its values as chips. */
    void setTemplate(const QString& text);

    /** @return What it holds, as a template. */
    QString templateText() const;

    /** @brief Puts a value where the cursor is. */
    void insertValue(const QString& key);

    /** @return How long its template is, against the limit. */
    int templateLength() const { return static_cast<int>(templateText().size()); }

    QSize sizeHint() const override;

signals:
    /** @brief Focus came in: the values panel puts values here from now on. */
    void focused();

protected:
    void focusInEvent(QFocusEvent* event) override;
    /** @brief On a value's chip: how it is shown, as a format. Elsewhere the usual menu. */
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool canInsertFromMimeData(const QMimeData* source) const override;
    void insertFromMimeData(const QMimeData* source) override;
    QMimeData* createMimeDataFromSelection() const override;

private:
    /** @return The one format all its words are written in: its own font, nothing else. */
    QTextCharFormat wordsFormat() const;

    /** @brief Every line as tall as the board's: room above and below the chips. */
    void spaceLines();

    /** @brief Puts a template's words and values where the cursor is. */
    void insertTemplate(const QString& text);

    /** @return The template of a part of the document. */
    QString templateOf(const QTextCursor& range) const;

    /** @return Where the chip under @p pos is, or -1 for none; @p key set to its value. */
    int chipAt(const QPoint& pos, QString* key) const;

    /** @brief Shows the chip at @p at, a value as @p key, in @p format; nothing if it is no longer there. */
    void applyFormat(int at, const QString& key, const QString& format);

    /** @brief Grows to fit its text, up to a few lines more than a short message needs. */

    void fitHeight();

    synapsys::ui::reflexes::Names names_;
    QFont chipFont_;    ///< The font the chips were drawn in; they are drawn again when it changes.
};
