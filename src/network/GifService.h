/**
 * @file GifService.h
 * @brief GIF search and GIF files, asked of the server.
 * @author SashexSRB
 *
 * The server searches KLIPY on the client's behalf (see the server's
 * GifSearch.h), so nothing here talks to the provider. Previews are kept in
 * memory for the session, so reopening the picker does not ask again.
 */

#pragma once

#include <QByteArray>
#include <QCache>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace synapsys::network {

    class SocketManager;

    /**
     * @class GifService
     * @brief Sends GIF requests and hands out what comes back.
     */
    class GifService : public QObject {
        Q_OBJECT

    public:
        /**
         * @struct Result
         * @brief One GIF from a search.
         */
        struct Result {
            QString id;           ///< KLIPY's id, which the server looks it up by.
            QString title;
            QSize   size;         ///< Of the file that would be sent.
            QSize   previewSize;
            qint64  bytes = 0;    ///< Of the file that would be sent.
        };

        /**
         * @brief Constructs the service.
         * @param socket The session.
         * @param parent Owner.
         */
        explicit GifService(SocketManager* socket, QObject* parent = nullptr);

        /**
         * @brief Asks for a page of results.
         * @param query What to search for; empty for trending.
         * @param page From 1.
         * @return A reference the answer carries.
         */
        QString search(const QString& query, int page);

        /**
         * @brief Asks for previews not already here or on their way.
         * @param ids GIFs from a result.
         */
        void fetchPreviews(const QStringList& ids);

        /**
         * @brief Asks for the file to send, or to star.
         * @param id A GIF from a result.
         */
        void fetchFull(const QString& id);

        /**
         * @brief A preview, if it has arrived.
         * @param id The GIF.
         * @return Its file, empty if not here.
         */
        QByteArray preview(const QString& id) const;

        /** @brief Forgets what is in flight, as when the connection went. */
        void reset();

        /** @return Whether the server searches GIFs at all, as it said at login. */
        bool available() const { return available_; }

        /**
         * @brief Records whether the server searches GIFs.
         * @param available What its login answer said.
         */
        void setAvailable(bool available);

    public slots:
        /**
         * @brief Takes an answer from the server.
         * @param magic Which one.
         * @param obj Its body.
         */
        void handleFrame(quint32 magic, const QJsonObject& obj);

    signals:
        /**
         * @brief A page of results arrived.
         * @param ref The request it answers.
         * @param page Which page.
         * @param hasNext Whether there are more.
         * @param results The GIFs.
         */
        void resultsReady(const QString& ref, int page, bool hasNext, const QVector<synapsys::network::GifService::Result>& results);

        /**
         * @brief A search failed.
         * @param ref The request.
         * @param error The server's code, such as GIFS_DISABLED.
         */
        void searchFailed(const QString& ref, const QString& error);

        /** @brief The server turned out to search GIFs, or not. */
        void availabilityChanged();

        /** @brief A preview arrived. */
        void previewReady(const QString& id);

        /**
         * @brief The file to send arrived.
         * @param id The GIF.
         * @param file The GIF file.
         */
        void fullReady(const QString& id, const QByteArray& file);

        /**
         * @brief The file to send could not be had.
         * @param id The GIF.
         * @param error Why.
         */
        void fullFailed(const QString& id, const QString& error);

    private:
        SocketManager* socket_;
        QCache<QString, QByteArray> previews_;   ///< By id, cost in KiB.
        QSet<QString> previewsPending_;
        QSet<QString> fullPending_;
        quint64 nextRef_ = 0;
        bool available_ = false;
    };

}
