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

/** @brief The list Ctrl+/ opens, shown in an overlay. */
class ShortcutsSheet : public QWidget {
    Q_OBJECT

public:
    /** @brief Builds the sheet. */
    explicit ShortcutsSheet(QWidget* parent = nullptr);

    /** @brief Shows only the rows whose words or keys hold @p text, and the groups that keep one. */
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
