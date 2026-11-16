/**
 * @file HubSection.h
 * @brief Server Settings › Plexus › Hubs (17g-5, board HubSettings): invites from linked servers, the hubs this server
 *        takes part in with "Members may join" and Leave hub, and the hubs hosted here with their servers, Channels,
 *        Close hub and "Invite a linked server"; New hub; the console's commands at the foot. 17g-6a: a hosted hub's
 *        Hub roles pop-up. 17g-6d: a hosted hub's Move… and the Moves: hubs going from here (state, progress, Cancel) and
 *        hubs asked to come here (Accept / Decline, then progress and Cancel).
 *
 * An Administrator's or the owner's page, as the server checks; every change goes as a frame and the page shows
 * what the server answers (HUB_ADMIN_CHANGED asks again).
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/hub/HubWire.h"

#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLabel;
class QVBoxLayout;
class HubNewDialog;
class HubChannelsDialog;
class HubCloseDialog;
class HubRolesDialog;
class HubMoveDialog;

/**
 * @class HubSection
 * @brief The Hubs tab of Settings › Plexus.
 */
class HubSection : public QWidget {
    Q_OBJECT
public:
    explicit HubSection(QWidget* parent = nullptr);

    /** @brief Whether this account may see it: asked for once allowed and shown. */
    void setAllowed(bool allowed);

    /** @brief One frame of the page (HUB_ADMIN_*, NEW, INVITE, ANSWER, WITHDRAW, REMOVE_SERVER, CLOSE, MAY_JOIN, CHANNEL). */
    void onFrame(quint32 magic, const QJsonObject& obj);

    /** @brief The connection ended: what is shown may be stale, asked for again when shown. */
    void onConnectionEnded();

    /** @brief This server's name, for its own rows. */
    void setHomeName(const QString& home);

    /** @brief This server's identity key, for its badge's color (D11). */
    void setOwnKey(const QByteArray& key) { ownKey_ = key; }

    /** @brief The linked servers that announce hub/v1, by alias: who may be invited. */
    void setInvitable(const QStringList& aliases);

    /** @brief The linked servers that announce hub/v1, by fingerprint and alias: where the operator may move a hub (17g-6d). */
    void setMoveTargets(const QVector<QPair<QString, QString>>& targets);

    /** @return How many hubs the tab lists: invites, taken part in and hosted. */
    int count() const;

    /** @brief Opens the New hub pop-up. */
    void openNew();

    /** @brief Asks for the page again. */
    void fetch();

    /** @return The state shown, for the UI harness. */
    const synapsys::controller::hubwire::Admin& admin() const { return admin_; }

    /** @return The New hub pop-up while open, for the UI harness. */
    HubNewDialog* newDialog() const;

    /** @return The Channels pop-up while open, for the UI harness. */
    HubChannelsDialog* channelsDialog() const;

    /** @brief Opens a hosted hub's Channels pop-up. */
    void openChannels(const QString& hubId);

    /** @brief Opens a hosted hub's Close hub confirmation. */
    void confirmClose(const QString& hubId);

    /** @brief Opens a hosted hub's Hub roles pop-up (17g-6a, C7). */
    void openRoles(const QString& hubId);

    /** @return The Hub roles pop-up while open, for the UI harness. */
    HubRolesDialog* rolesDialog() const;

    /** @brief Opens a hosted hub's Move pop-up (17g-6d): to any linked server announcing hub/v1. */
    void openMove(const QString& hubId);

    /** @return The Move pop-up while open, for the UI harness. */
    HubMoveDialog* moveDialog() const;

signals:
    /** @brief A request of the page: SocketManager::sendHubRequest. */
    void requestHub(quint32 magic, const QJsonObject& body);

    /** @brief count() changed. */
    void countChanged(int count);

protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void rebuild();
    void send(quint32 magic, const QJsonObject& body);
    QString errorText(const QString& word) const;
    QString agoText(qint64 ms) const;
    QString sinceText(qint64 ms) const;

    /** @brief The Moves at the top of the page (17g-6d): outgoing and incoming rows. */
    void addMoves(QWidget* host);

    /** @return A move's state in words: waiting for an answer, copying (n of m), switching. */
    QString moveStateText(const QString& state, qint64 done, qint64 total) const;

    bool allowed_ = false;
    bool stale_ = true;
    bool fetching_ = false;
    synapsys::controller::hubwire::Admin admin_;
    QString home_;
    QByteArray ownKey_;
    QStringList invitable_;
    QVector<QPair<QString, QString>> moveTargets_;   ///< Fingerprint, alias.
    QSet<QString> busy_;            ///< Rows with a request on its way, by hub key.
    QString lastError_;

    QVBoxLayout* body_ = nullptr;
    QLabel* footerCommands_ = nullptr;
    QLabel* footerLead_ = nullptr;
    QPointer<HubNewDialog> newDialog_;
    QPointer<HubChannelsDialog> channelsDialog_;
    QPointer<HubCloseDialog> closeDialog_;
    QPointer<HubRolesDialog> rolesDialog_;
    QPointer<HubMoveDialog> moveDialog_;
    QString moveAsked_;             ///< The hub a move was asked for from the Move pop-up, until its answer.
};
