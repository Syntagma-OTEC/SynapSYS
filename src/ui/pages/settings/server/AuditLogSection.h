/**
 * @file AuditLogSection.h
 * @brief The server settings section that lists what was done to the server.
 * @author SashexSRB
 *
 * Newest first, a page at a time, filtered by kind of action and by who did
 * it. One card holds the filters and the entries under a heading for each
 * day: the time, who did it, and what happened with what changed under it.
 * The server decides what a reader may know: a channel hidden
 * from them comes as hidden, and is shown as such. Every name in an entry
 * is someone's own text and is shown as plain text, never as markup.
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <QDate>
#include <QHash>
#include <QJsonObject>
#include <QStringList>
#include <QVector>

class QAbstractItemModel;
class QBoxLayout;
class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

/**
 * @class AuditLogSection
 * @brief Pages through the audit log, as the server sends it.
 */
class AuditLogSection : public synapsys::ui::SettingsSection
{
    Q_OBJECT

public:
    /**
     * @brief Builds the section, empty until it is first shown.
     * @param members The accounts, for the filter by who did it; may be null.
     * @param parent Parent widget.
     */
    explicit AuditLogSection(QAbstractItemModel* members, QWidget* parent = nullptr);

    /**
     * @brief Takes a page the server sent.
     *
     * Only the answer to the request last made counts; an earlier one, as
     * after a filter changed, is dropped.
     *
     * @param response {ref, entries, hasMore} or {ref, error}.
     */
    void onPage(const QJsonObject& response);

    /** @brief Asks for the newest entries again, under the filters chosen. */
    void reload();

    /** @brief A moment the server sent as milliseconds, as the reader writes dates and times. */
    static QString moment(const QJsonValue& msText);

    /** @brief A slow mode length: off, seconds, minutes or hours. */
    static QString slowLength(int seconds);

    /**
     * @brief The line that says what an entry records.
     * @param entry One entry, as the server sent it.
     * @return Who did what, to what; translated.
     */
    static QString summary(const QJsonObject& entry);

    /**
     * @brief What changed, one line each.
     * @param entry One entry, as the server sent it.
     * @return The lines; none when there is nothing more to say or it is hidden.
     */
    static QStringList detailLines(const QJsonObject& entry);

signals:
    /**
     * @brief A page should be asked for.
     * @param query {ref, limit, group?, actorId?, before?}; see MAGIC_AUDIT_LOG_REQUEST.
     */
    void requestAuditLog(const QJsonObject& query);

protected:
    /** @brief Loads the newest page the first time the section is shown. */
    void showEvent(QShowEvent* event) override;

    /** @brief Re-reads every string after a language switch, and measures the columns again after a new look. */
    void changeEvent(QEvent* event) override;

    /** @brief Puts each entry's time and who over what happened once the section is narrow, beside it otherwise. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /**
     * @brief Asks for a page.
     * @param before The id of the oldest entry shown, or empty for the newest.
     */
    void request(const QString& before);

    /** @brief Asks for the page after the last one shown. */
    void loadMore();

    /** @brief Fills the who-did-it filter from the accounts, keeping the choice. */
    void fillActors();

    /** @brief Shows every entry again, as after a language switch. */
    void rebuildRows();

    /**
     * @brief Adds one entry's row at the bottom, under a new day's heading when its day is not the last one's.
     * @param entry The entry.
     */
    void addRow(const QJsonObject& entry);

    /**
     * @brief Adds a day's heading at the bottom: Today, Yesterday, or the date as the reader writes it.
     * @param day The day, in local time.
     */
    void addDay(const QDate& day);

    /** @brief How wide the time and who columns are, from the words they hold in the look of now. */
    void measureColumns();

    /** @brief One entry's row: its layout, and the labels the columns line up. */
    struct EntryRow {
        QBoxLayout* layout;
        QLabel* time;
        QLabel* by;
        QLabel* what;
    };

    /**
     * @brief Lays out a row in columns, or its time and who over what happened when narrow.
     * @param row The row.
     */
    void shapeRow(const EntryRow& row);

    /** @brief Says what the list holds when it holds nothing, or that it is loading. */
    void updateStatus();

    /** @brief Sets every string. */
    void retranslate() override;

    QAbstractItemModel* members_ = nullptr;

    /** @brief The names the who-did-it filter was last filled with, by account: a change of anything else leaves it be. */
    QHash<qint64, QString> actorNames_;

    /** @brief The roster changed while this section was not on screen: the filter is filled when it comes into view. */
    bool actorsStale_ = false;
    QComboBox* group_ = nullptr;
    QComboBox* actor_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QPushButton* more_ = nullptr;
    QLabel* groupLabel_ = nullptr;
    QLabel* actorLabel_ = nullptr;

    /** @brief The muted TIME / BY / WHAT line over the entries; hidden while there are none, and when narrow. */
    QWidget* header_ = nullptr;
    QLabel* timeHead_ = nullptr;
    QLabel* byHead_ = nullptr;
    QLabel* whatHead_ = nullptr;

    /** @brief Nothing to show, or loading: an icon over one line. */
    QWidget* empty_ = nullptr;
    QLabel* emptyIcon_ = nullptr;
    QLabel* status_ = nullptr;

    /** @brief The day headings and entries. */
    QVBoxLayout* rows_ = nullptr;

    /** @brief The card's foot with Load more, shown while older entries match. */
    QWidget* foot_ = nullptr;

    /** @brief The entries shown, in order, to show again after a language switch. */
    QVector<QJsonObject> entries_;

    /** @brief The rows shown, to lay out again when the width or the look changes. */
    QVector<EntryRow> shown_;

    /** @brief The day of the last row shown; a row of another day starts under a heading. */
    QDate lastDay_;

    /** @brief How wide the time and who columns are. */
    int timeWidth_ = 0;
    int byWidth_ = 0;

    /** @brief Whether the rows are stacked: time and who over what happened. */
    bool narrow_ = false;

    /** @brief The reference of the request waited for; empty when none is. */
    QString pending_;

    /** @brief Whether the request waited for adds to the list rather than starting it again. */
    bool pendingAppends_ = false;

    /** @brief Counts requests, so each has a reference of its own. */
    int requests_ = 0;

    /** @brief Whether older entries match as well. */
    bool hasMore_ = false;

    /** @brief The last load failed. */
    bool failed_ = false;

    /** @brief Whether the newest page has been asked for yet. */
    bool loaded_ = false;
};
