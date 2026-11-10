/**
 * @file NotebookPanel.h
 * @brief The right column beside an open notebook: its search, its pinned notes, and where they are kept.
 * @author SashexSRB
 */

#pragma once

#include <QDateTime>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;

/**
 * @class NotebookPanel
 * @brief Shows the pinned notes, or what a search finds, and asks for a note to be shown.
 *
 * Every word in it is the user's own note, shown as plain text.
 */
class NotebookPanel : public QWidget {
    Q_OBJECT

public:
    /** @brief One note as a row shows it. */
    struct Row {
        QString   id;
        QString   text;
        QDateTime when;
    };

    explicit NotebookPanel(QWidget* parent = nullptr);

    /** @brief The open notebook's name, for the search box's hint, and its pinned notes, newest pin first. */
    void setNotebook(const QString& name, const QVector<Row>& pinned);

    /** @brief What the search found, newest first; shown while there is something typed. */
    void setFound(const QVector<Row>& found);

    /** @return What is typed in the search box. */
    QString query() const;

    /** @brief Empties the search box. */
    void clearSearch();

    void retranslate();

signals:
    /** @brief Something was typed or taken out of the search box. */
    void searchChanged(const QString& query);

    /** @brief A note was clicked: shown in the list. */
    void noteActivated(const QString& noteId);

private:
    void showRows(const QVector<Row>& rows);
    void refreshHeading();

    QString notebookName_;
    QVector<Row> pinned_;
    QVector<Row> found_;

    QLineEdit* search_ = nullptr;
    QLabel* heading_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* note_ = nullptr;
};
