/**
 * @file PlexusSection.h
 * @brief Server Settings › Plexus: the servers this one is linked with, adding and removing them, and blocked servers.
 * @author SashexSRB
 *
 * For an Administrator or the owner, as the server checks it. Two operators
 * link their servers by each adding the other's name, address and
 * fingerprint; the link comes up once both did. The page shows every link
 * with its state, what waits in its queue, and what can be done about it:
 * pausing, resuming, comparing a key that changed, removing. It asks the
 * server for the list whenever it is shown, after a reconnect, and whenever
 * the server says it changed (Magic::PlexusLinksChanged).
 *
 * Wide, the links are a table as the board draws it (PlexusLinks); narrow,
 * each link's columns go onto lines of their own under its name.
 */

#pragma once

#include "src/network/wire/PlexusFormat.h"
#include "src/ui/base/panels/SettingsSection.h"

#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVector>

enum class Magic : quint32;

class ElidedLabel;
class QDialog;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
namespace synapsys::ui { class ServerIcon; }

/** @brief The links to other servers, as the server keeps them. */
class PlexusSection : public synapsys::ui::SettingsSection {
    Q_OBJECT
public:
    using State = synapsys::ui::plexus::LinkState;
    using Link = synapsys::ui::plexus::Link;
    using BlockedServer = synapsys::ui::plexus::BlockedServer;
    using BlockedUser = synapsys::ui::plexus::BlockedUser;

    /** @brief Builds the section, empty until the server's list comes. */
    explicit PlexusSection(QWidget* parent = nullptr);

    /**
     * @brief Whether the viewer may see links: an Administrator or the owner.
     *
     * Gaining it while shown asks for the list; losing it forgets the list.
     */
    void setAllowed(bool allowed);

    /** @brief A Plexus frame from the server: an answer to one of this section's requests, or LINKS_CHANGED. */
    void onFrame(Magic magic, const QJsonObject& obj);

    /** @brief The connection ended: what was asked gets no answer, and the list is asked for again once back. */
    void onConnectionEnded() override;

    /** @brief "4 of 64 links", for the line under the section's title; empty before the list came. */
    QString countText() const;

    /** @brief This server's name, for "Their messages never reach any member of <home>." */
    void setHomeName(const QString& home);

    /** @brief Says its words again in the current language. */
    void retranslate() override;

    /** @return The links as last shown. */
    const QVector<Link>& links() const { return list_.links; }

    /** @return The blocked remote users as last shown. */
    const QVector<BlockedUser>& blockedUsers() const { return list_.blockedUsers; }

    /** @brief Opens "Block a remote user". */
    void openUserBlock();

    /** @return "Block a remote user" while it is open, for the UI harness. */
    QDialog* userBlockDialog() const { return userBlockDialog_.data(); }

    /** @brief Opens "Block a server": for a linked server by its name, or with an empty @p alias for a fingerprint typed in. */
    void openServerBlock(const QString& alias = QString());

    /** @return "Block a server" while it is open, for the UI harness. */
    QDialog* serverBlockDialog() const { return serverBlockDialog_.data(); }

    /** @return "name@alias", "#id@alias", or without "@alias" when the server is not known. */
    static QString blockedUserShown(const BlockedUser& user);

signals:
    /** @brief Something to send to the server: one of the Magic::Plexus* client frames. */
    void requestPlexus(Magic magic, const QJsonObject& body);

    /** @brief The count under the title changed; see countText(). */
    void countChanged(const QString& text);

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

    /** @brief The scroll area's width changed: the section may get more or less room than it holds. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief The widgets of one link's row, placed in its grid as wide or narrow as the table is. */
    struct Row {
        QWidget* widget = nullptr;
        QGridLayout* grid = nullptr;
        QWidget* server = nullptr;
        ElidedLabel* name = nullptr;
        ElidedLabel* host = nullptr;
        QLabel* fingerprint = nullptr;
        QLabel* features = nullptr;
        QWidget* state = nullptr;
        QLabel* stateText = nullptr;
        QLabel* queued = nullptr;
        QWidget* actions = nullptr;
        QString queuedWide;
        QString queuedNarrow;
    };

    // --- Requests ---
    /** @brief Asks for the list, or once more after the one on its way. */
    void fetch();

    /** @brief Sends a request about one link and holds its buttons until the answer. */
    void sendFor(Magic magic, const QJsonObject& body);

    /** @brief Checks the Add link fields here first, then asks the server. */
    void add();

    // --- Answers ---
    void onList(const QJsonObject& obj);
    void onAdded(const QJsonObject& obj);
    void onActionAnswered(Magic magic, const QJsonObject& obj);

    /** @return What the server's error code means, for a notice. */
    QString errorText(const QString& code) const;

    /** @return Why a PLEXUS_USER_BLOCK was refused, in words; @p alias is the server it named. */
    QString userBlockErrorText(const QString& code, const QString& alias) const;

    /** @brief Shows an error under one of the Add link fields, or under the row; clears every other. */
    void showAddError(int field, const QString& text);

    // --- Building ---
    /** @brief This server's own card: its name, its whole fingerprint, selectable, and Copy. */
    void buildOwnCard(QVBoxLayout* column);
    void buildAddCard(QVBoxLayout* column);
    void buildTable(QVBoxLayout* column);
    void buildPanels(QVBoxLayout* column);
    void buildFooter(QVBoxLayout* column);

    /** @brief Builds the table's rows again from the links, and the blocked servers' panel. */
    void refresh();

    /** @brief Makes every link's row again, for the links as they are and the table's width as it is. */
    void rebuildRows();
    Row makeRow(const Link& link);

    /** @brief Puts a row's widgets in its grid: the board's columns, or lines under its name. */
    void placeRow(Row& row, bool wide);

    /** @brief The table as wide or narrow as its width, and the Add link fields likewise. */
    void fitToWidth();

    /** @brief Opens the Compare key pop-up for a link that presented another key. */
    void compareKey(const QString& alias);

    /** @brief Asks before removing a link. */
    void confirmRemove(const QString& alias);

    /** @brief Sends a block or an unblock of a server by its fingerprint (wire form), its buttons held until the answer. */
    void sendServerBlock(const QString& fingerprint, bool blocked);

    /** @return The link of that name, or null. */
    const Link* linkNamed(const QString& alias) const;

    /** @return The state's words: "Up", "Unreachable since 11:24 · last error: …". */
    QString stateText(const Link& link) const;

    /** @return "ok", "warn", "danger" or "muted": the color of the state's dot and words. */
    static QString stateTone(const Link& link);

    /** @return Whether a key other than the pinned one waits for a decision: cut off, or up through the pinned key reaching us. */
    static bool keyPending(const Link& link);

    // --- State ---
    bool allowed_ = false;
    bool loaded_ = false;          ///< The list came at least once.
    bool stale_ = true;            ///< What is shown may be out of date: asked for again when shown.
    bool fetching_ = false;
    bool fetchAgain_ = false;
    bool adding_ = false;
    bool wide_ = true;
    bool rebuilding_ = false;
    bool placed_ = false;         ///< The rows, panels and footer were laid out for wide_ at least once.
    int columns_[5] = { 0, 0, 0, 0, 0 };   ///< While wide: server, fingerprint, features, queued, actions.
    QSet<QString> busy_;           ///< Links with a request on its way, their buttons held.
    QSet<QString> busyBlocked_;    ///< Blocked servers being unblocked, by fingerprint.
    QSet<QString> busyUsers_;      ///< Blocked remote users being unblocked, by "<fingerprint>/<userId>".
    bool blockPending_ = false;    ///< "Block a remote user" sent its frame and waits for the answer.

    synapsys::ui::plexus::LinkList list_;
    QString lastFetchError_;

    // --- Widgets ---
    QFrame* addCard_ = nullptr;
    QLabel* addTitle_ = nullptr;
    QGridLayout* addGrid_ = nullptr;
    QLabel* nameLabel_ = nullptr;
    QLabel* addressLabel_ = nullptr;
    QLabel* fingerprintLabel_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* address_ = nullptr;
    QLineEdit* fingerprint_ = nullptr;
    QLabel* nameError_ = nullptr;
    QLabel* addressError_ = nullptr;
    QLabel* fingerprintError_ = nullptr;
    QLabel* formError_ = nullptr;
    QPushButton* addButton_ = nullptr;
    QFrame* ownCard_ = nullptr;
    synapsys::ui::ServerIcon* ownIcon_ = nullptr;
    QLabel* ownTitle_ = nullptr;
    ElidedLabel* ownName_ = nullptr;
    QLabel* ownFingerprintText_ = nullptr;
    QPushButton* copy_ = nullptr;
    QLabel* ownNote_ = nullptr;

    QFrame* table_ = nullptr;
    QWidget* header_ = nullptr;
    QVector<QLabel*> headerCells_;
    QVBoxLayout* rowsLayout_ = nullptr;
    QLabel* empty_ = nullptr;
    QVector<Row> rows_;

    QGridLayout* panels_ = nullptr;
    QFrame* blockedPanel_ = nullptr;
    QFrame* usersPanel_ = nullptr;    ///< BLOCKED REMOTE USERS: the right half while wide, under the servers' when narrow.
    QLabel* usersHeading_ = nullptr;
    QVBoxLayout* usersList_ = nullptr;
    QLabel* usersNote_ = nullptr;
    QPushButton* userBlock_ = nullptr;
    QString home_;
    QLabel* blockedHeading_ = nullptr;
    QVBoxLayout* blockedList_ = nullptr;
    QLabel* blockedNote_ = nullptr;
    QPushButton* serverBlock_ = nullptr;

    QFrame* footer_ = nullptr;
    QGridLayout* footerGrid_ = nullptr;
    QLabel* footerLead_ = nullptr;
    QLabel* footerCommands_ = nullptr;
    QLabel* footerAudit_ = nullptr;

    /** @brief The pop-ups open now: closed when what they ask about is gone or changed. */
    QPointer<QDialog> keyDialog_;
    QPointer<QDialog> removeDialog_;
    QPointer<QDialog> userBlockDialog_;
    QPointer<QDialog> serverBlockDialog_;
};
