/**
 * @file DocsHistoryDialog.h
 * @brief A docs page's versions: each read as it was, or as what changed from the one before, and brought back.
 * @author SashexSRB
 *
 * The dialog only shows; its controller fetches. It asks for a version's
 * words when one is picked, and for the one before it to compare with, and
 * keeps each it was given.
 */

#pragma once

#include "src/ui/components/elements/Docs/DocsPageView.h"

#include <QDialog>
#include <QHash>
#include <QSet>
#include <QVector>

class QLabel;
class QListWidget;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTextEdit;

/**
 * @class DocsHistoryDialog
 * @brief The history of one page.
 */
class DocsHistoryDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief A version as the list shows it. */
    struct Entry {
        int version = 0;
        QString label;        ///< "12 · ritsuko · 2 days ago".
    };

    /**
     * @param current The page's version now, which is not brought back.
     * @param canRestore Whether this account may bring one back.
     */
    DocsHistoryDialog(const QString& pageTitle, int current, bool canRestore, QWidget* parent = nullptr);

    /** @brief More of the list, older ones after; @p more says whether there are older still. */
    void addEntries(const QVector<Entry>& entries, bool more);

    /** @brief A version's words, as asked for. */
    void setVersion(int version, const DocsPageView::Content& content);

    /** @brief A version that could not be had. */
    void setVersionMissing(int version, const QString& why);

    /** @brief Opens the newest of those listed, or @p version if it is listed. */
    void pick(int version = 0);

    /** @return The page view, for whoever handles what is clicked in it. */
    DocsPageView* page() const { return page_; }

signals:
    /** @brief A version's words are wanted. */
    void versionWanted(int version);

    /** @brief Older versions are wanted, after those listed. */
    void moreWanted();

    /** @brief The version shown is to be brought back. */
    void restoreRequested(int version);

private:
    /** @brief Shows the version picked, as asked: read, or its changes. */
    void refresh();

    /** @brief Asks for a version's words, once. */
    void want(int version);

    QListWidget*    list_ = nullptr;
    QPushButton*    more_ = nullptr;
    QPushButton*    asPage_ = nullptr;
    QPushButton*    asChanges_ = nullptr;
    QStackedWidget* views_ = nullptr;
    QScrollArea*    pageScroll_ = nullptr;
    DocsPageView*   page_ = nullptr;
    QTextEdit*      changes_ = nullptr;
    QLabel*         note_ = nullptr;
    QPushButton*    restore_ = nullptr;

    QHash<int, DocsPageView::Content> contents_;
    QHash<int, QString> missing_;
    QSet<int> asked_;
    int current_ = 0;
    bool canRestore_ = false;
    int shown_ = 0;
};
