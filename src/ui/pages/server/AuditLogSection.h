/**
 * @file AuditLogSection.h
 * @brief The server settings section that lists what was done to the server.
 * @author SashexSRB
 *
 * Newest first, a page at a time, filtered by kind of action and by who did
 * it. Each entry is one line saying who did what, the time, and below it
 * what changed. The server decides what a reader may know: a channel hidden
 * from them comes as hidden, and is shown as such. Every name in an entry
 * is someone's own text and is shown as plain text, never as markup.
 */

#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QAbstractItemModel;
class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

/**
 * @class AuditLogSection
 * @brief Pages through the audit log, as the server sends it.
 */
class AuditLogSection : public QWidget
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

    /**
     * @brief The line that says what an entry records.
     * @param entry One entry, as the server sent it.
     * @return Who did what, to what; translated.
     */
    /** @brief A moment the server sent as milliseconds, as the reader writes dates and times. */
    static QString moment(const QJsonValue& msText);

    /** @brief A slow mode length: off, seconds, minutes or hours. */
    static QString slowLength(int seconds);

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

    /** @brief Re-reads every string after a language switch. */
    void changeEvent(QEvent* event) override;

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
     * @brief Adds one entry's row at the bottom.
     * @param entry The entry.
     */
    void addRow(const QJsonObject& entry);

    /** @brief Says what the list holds when it holds nothing, or that it is loading. */
    void updateStatus();

    /** @brief Sets every string. */
    void retranslate();

    QAbstractItemModel* members_ = nullptr;
    QComboBox* group_ = nullptr;
    QComboBox* actor_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QPushButton* more_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* groupLabel_ = nullptr;
    QLabel* actorLabel_ = nullptr;
    QVBoxLayout* rows_ = nullptr;

    /** @brief The entries shown, in order, to show again after a language switch. */
    QVector<QJsonObject> entries_;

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
