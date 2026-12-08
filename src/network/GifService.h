/**
 * @file GifService.h
 * @brief GIF search and GIF files, asked of the server.
 * @author SashexSRB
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

enum class Magic : quint32;

namespace synapsys::network {

    class SocketManager;

    /** @brief Sends GIF requests and hands out what comes back. */
    class GifService : public QObject {
        Q_OBJECT

    public:
        /** @brief One GIF from a search. */
        struct Result {
            QString id;           ///< KLIPY's id, which the server looks it up by.
            QString title;
            QSize   size;         ///< Of the file that would be sent.
            QSize   previewSize;
            qint64  bytes = 0;    ///< Of the file that would be sent.
        };

        /** @brief Constructs the service. */
        explicit GifService(SocketManager* socket, QObject* parent = nullptr);

        /** @brief Asks for a page of results. @p query: What to search for; empty for trending. @return A reference the answer carries. */
        QString search(const QString& query, int page);

        /** @brief Asks for previews not already here or on their way. */
        void fetchPreviews(const QStringList& ids);

        /** @brief Asks for the file to send, or to star. */
        void fetchFull(const QString& id);

        /** @brief A preview, if it has arrived. @return Its file, empty if not here. */
        QByteArray preview(const QString& id) const;

        /** @brief Forgets what is in flight, as when the connection went. */
        void reset();

        /** @return Whether the server searches GIFs at all, as it said at login. */
        bool available() const { return available_; }

        /** @brief Records whether the server searches GIFs. */
        void setAvailable(bool available);

    public slots:
        /** @brief Takes an answer from the server. */
        void handleFrame(Magic magic, const QJsonObject& obj);

    signals:
        /** @brief A page of results arrived. */
        void resultsReady(const QString& ref, int page, bool hasNext, const QVector<synapsys::network::GifService::Result>& results);

        /** @brief A search failed. */
        void searchFailed(const QString& ref, const QString& error);

        /** @brief The server turned out to search GIFs, or not. */
        void availabilityChanged();

        /** @brief A preview arrived. */
        void previewReady(const QString& id);

        /** @brief The file to send arrived. */
        void fullReady(const QString& id, const QByteArray& file);

        /** @brief The file to send could not be had. */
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
