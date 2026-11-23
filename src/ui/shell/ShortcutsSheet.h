/**
 * @file ShortcutsSheet.h
 * @brief Every keyboard shortcut the chat has, in groups, with a filter.
 * @author SashexSRB
 */

#pragma once

#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;

/**
 * @class ShortcutsSheet
 * @brief The list Ctrl+/ opens, shown in an overlay.
 *
 * Fixed for now: the keys are the ones the chat binds, named as the platform
 * names them (Ctrl reads ⌘ on macOS). Typing filters the rows by what they do
 * or by their keys.
 */
class ShortcutsSheet : public QWidget {
    Q_OBJECT

public:
    /**
     * @brief Builds the sheet.
     * @param parent Parent widget.
     */
    explicit ShortcutsSheet(QWidget* parent = nullptr);

    /**
     * @brief Shows only the rows whose words or keys hold @p text, and the groups that keep one.
     * @param text What was typed; empty for every row.
     */
    void filter(const QString& text);

    /** @return How many rows show now. */
    int visibleRows() const;

    /** @brief As wide as the board has it; the overlay narrows it for a small window. */
    QSize sizeHint() const override;

private:
    /** @brief One row: the widget, and the words and keys it is found by. */
    struct Row {
        QWidget* widget = nullptr;
        QString words;
    };

    /** @brief One group: its heading and its rows. */
    struct Group {
        QWidget* box = nullptr;
        QVector<Row> rows;
    };

    QLineEdit* filter_ = nullptr;
    QLabel* none_ = nullptr;
    QVector<Group> groups_;
};
