/**
 * @file SearchPanel.h
 * @brief Search, in place of the members list: a field, what it can be narrowed by, and what it found.
 * @author SashexSRB
 *
 * While nothing is typed, or while a filter is, the panel lists what can
 * come next: the filters, then the members, channels or kinds of attachment
 * a filter can name. Once there is something to look for, it lists what was
 * found, newest first, each with its author, its time, where it is and the
 * words that matched marked; further pages come in as the list is scrolled
 * to its end.
 */

#pragma once

#include "src/model/SearchText.h"

#include <QDateTime>
#include <QVector>
#include <QWidget>

class BusyOverlay;
class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QToolButton;
class SearchResultDelegate;
class SearchHintDelegate;

/**
 * @class SearchPanel
 * @brief The search field and its results, shown where the members list was.
 */
class SearchPanel : public QWidget {
    Q_OBJECT
public:
    /** @brief One message found. */
    struct Result {
        QString   messageId;   ///< The message.
        QString   channelId;   ///< Where it is; empty in a conversation.
        QString   channelName; ///< Its name, shown beside the author; empty in a conversation.
        QString   author;      ///< Who wrote it.
        QDateTime sent;        ///< When.
        QString   text;        ///< What it says, plain and on one line.
    };

    /** @brief One suggestion for what to type next. */
    struct Hint {
        QString key;    ///< The filter it is, or completes.
        QString value;  ///< The value it fills in; empty to type one.
        QString label;  ///< What it shows, as "from:" or a member's name.
        QString detail; ///< Shown muted beside it.
    };

    /** @param parent The page it is part of. */
    explicit SearchPanel(QWidget* parent);

    /** @return The field the query is typed in. */
    QLineEdit* field() const { return field_; }

    /** @brief Lists suggestions instead of results. */
    void showHints(const QVector<Hint>& hints);

    /** @return The suggestions shown, in order. */
    const QVector<Hint>& hints() const { return hints_; }

    /** @brief Shows that a search is on its way, after a moment, over whatever is listed. */
    void setSearching();

    /**
     * @brief Shows what was found.
     * @param results This page, newest first.
     * @param total How many match in all.
     * @param more Whether another page follows.
     * @param append Whether this page follows the ones shown; otherwise it replaces them.
     * @param terms The words to mark.
     */
    void setResults(const QVector<Result>& results, qint64 total, bool more, bool append,
                    const QVector<synapsys::model::search::Term>& terms);

    /** @brief Keeps the results shown and says beside their count why no more came; no more are asked for (17g-6b). */
    void setNote(const QString& note);

    /** @brief Shows a line of text instead of results: why there are none, or what is wrong. */
    void setMessage(const QString& text);

    /** @return The results shown, in order. */
    const QVector<Result>& results() const { return results_; }

    /** @return Whether the last page of results said more follow. */
    bool hasMore() const { return more_; }

signals:
    /** @brief The text changed, or the cursor moved within it. */
    void queryEdited();
    /** @brief Return was pressed in the field. */
    void submitted();
    /** @brief The cross was clicked, or Escape pressed. */
    void closeRequested();
    /** @brief A suggestion was chosen. */
    void hintChosen(int index);
    /** @brief A result was clicked. */
    void resultActivated(int index);
    /** @brief The results were scrolled to their end, and more follow. */
    void moreWanted();

protected:
    /** @brief Re-reads its text after a language switch. */
    void changeEvent(QEvent* event) override;
    /** @brief Escape in the field closes the panel; up and down walk the suggestions. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class SearchResultDelegate;
    friend class SearchHintDelegate;

    void retranslate();
    void stopSpinner();

    QLineEdit*      field_ = nullptr;
    QToolButton*    close_ = nullptr;
    QLabel*         summary_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QListWidget*    hintList_ = nullptr;
    QListWidget*    resultList_ = nullptr;
    QLabel*         message_ = nullptr;
    BusyOverlay*    spinner_ = nullptr;

    QVector<Hint>   hints_;
    QVector<Result> results_;
    QVector<synapsys::model::search::Term> terms_;
    qint64 total_ = 0;
    bool   more_ = false;
    bool   loadingMore_ = false;
};
