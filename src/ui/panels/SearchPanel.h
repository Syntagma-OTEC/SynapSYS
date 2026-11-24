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
#include "src/ui/base/panels/MessageRef.h"
#include "src/ui/base/panels/PagedListPanel.h"
#include "src/ui/base/panels/RowsModel.h"

#include <QVector>

class BusyOverlay;
class QLabel;
class QLineEdit;

/** @brief The search field and its results, shown where the members list was. */
class SearchPanel : public synapsys::ui::PagedListPanel {
    Q_OBJECT
public:
    /** @brief One message found; where is the channel's name, empty in a conversation. */
    using Result = synapsys::ui::MessageRef;

    /** @brief One suggestion for what to type next. */
    struct Hint {
        QString key;    ///< The filter it is, or completes.
        QString value;  ///< The value it fills in; empty to type one.
        QString label;  ///< What it shows, as "from:" or a member's name.
        QString detail; ///< Shown muted beside it.
    };

    /** @brief Builds the panel, a page of @p parent. */
    explicit SearchPanel(QWidget* parent);

    /** @return The field the query is typed in. */
    QLineEdit* field() const { return field_; }

    /** @brief Lists suggestions instead of results. */
    void showHints(const QVector<Hint>& hints);

    /** @return The suggestions shown, in order. */
    const QVector<Hint>& hints() const { return hints_->rows(); }

    /** @brief Shows that a search is on its way, after a moment, over whatever is listed. */
    void setSearching();

    /** @brief This page of @p results (newest first) of @p total, after those shown (@p append) or in their place; @p terms marked. */
    void setResults(const QVector<Result>& results, qint64 total, bool more, bool append,
                    const QVector<synapsys::model::search::Term>& terms);

    /** @brief Keeps the results shown and says beside their count why no more came; no more are asked for. */
    void setNote(const QString& note);

    /** @brief Shows a line of text instead of results: why there are none, or what is wrong. */
    void setMessage(const QString& text);

    /** @return The results shown, in order. */
    const QVector<Result>& results() const { return results_->rows(); }

    /** @return The words the results mark. */
    const QVector<synapsys::model::search::Term>& terms() const { return terms_; }

    /** @return Whether the last page of results said more follow. */
    bool hasMore() const { return more_; }

signals:
    /** @brief The text changed, or the cursor moved within it. */
    void queryEdited();

    /** @brief Return was pressed in the field. */
    void submitted();

    /** @brief A suggestion was chosen. */
    void hintChosen(int index);

    /** @brief A result was clicked. */
    void resultActivated(int index);

protected:
    /** @brief Re-reads its text after a language switch. */
    void changeEvent(QEvent* event) override;

    /** @brief Escape in the field closes the panel; up and down walk the suggestions. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void retranslate();
    void stopSpinner();

    QLineEdit*   field_ = nullptr;
    QLabel*      summary_ = nullptr;
    QListView*   hintList_ = nullptr;
    BusyOverlay* spinner_ = nullptr;
    synapsys::ui::RowsModel<Hint>*   hints_ = nullptr;
    synapsys::ui::RowsModel<Result>* results_ = nullptr;
    QVector<synapsys::model::search::Term> terms_;
    qint64 total_ = 0;
    bool   more_ = false;
};
