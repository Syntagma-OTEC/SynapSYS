/** @file DataDownload.h @brief "Download my data": asks under the password, fetches the server's archive and adds the account's own channel files. */
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>

class QIODevice;

namespace synapsys::network { class AttachmentTransfer; }

namespace synapsys::controller {

    class MessageController;

    /** @brief One download at a time, from the request to the saved archive; lives as long as the app. */
    class DataDownload : public QObject {
        Q_OBJECT
    public:
        /** @brief Where it stands. */
        enum class State { Idle, Asked, Building, Fetching, Packing, Saved, Failed };

        /** @brief A file named in the account's messages. */
        struct File {
            QString id;
            QByteArray key;
            QString name;
            qint64 sealedBytes = 0;
            bool image = false;   ///< Sealed in one piece (AttachmentCrypto), not in segments (FileCrypto).
            QString sealedPath;   ///< Where its sealed copy is, once fetched.
        };

        DataDownload(MessageController& messages, network::AttachmentTransfer& transfer, QObject* parent = nullptr);

        /** @brief Takes the next answer as this device's request, saved at @p path once it is ready; the password goes through AuthController. @return false while one downloads. */
        bool expect(const QString& path);

        /** @return Every file named in the "content" of the archive's data/*.json lines, once each. */
        static QVector<File> filesNamedIn(QIODevice& archive);

        /** @brief Writes the archive at @p archivePath to @p path with each fetched file of @p files opened under files/. @return Files that did not open; -1 when it was not written. */
        static int repack(const QString& archivePath, const QString& path, const QVector<File>& files);

        State state() const { return state_; }
        /** @return How far the current step is, 0 to 100. */
        int percent() const { return percent_; }
        /** @return Where the archive went (Saved), or why it did not (Failed). */
        QString detail() const { return detail_; }
        /** @return Files the archive could not have: gone, or not readable any more. */
        int missingFiles() const { return missing_; }

    signals:
        /** @brief The request was answered; @p error translated, empty when it was taken. */
        void answered(bool ok, const QString& error);
        /** @brief state(), percent() or detail() changed. */
        void changed();
        /** @brief Another device asked for the account's data. */
        void requestedElsewhere();

    private:
        void onAnswer(bool ok, const QJsonObject& answer, const QString& error);
        void onNotice(const QJsonObject& notice);
        void fetchArchive(const QJsonObject& ready);
        void onSaved(const QString& id, const QString& path);
        void onFailed(const QString& id, const QString& error);
        void fetchNextFile();
        void pack();
        void set(State state, int percent = 0, const QString& detail = {});
        void cleanUp();

        network::AttachmentTransfer& transfer_;
        State state_ = State::Idle;
        int percent_ = 0;
        QString detail_;
        QString path_;
        QString archiveId_;
        QString work_;          ///< A fresh folder beside path_ made for this download, for the archive and the files on their way.
        QVector<File> files_;
        int next_ = 0;
        int missing_ = 0;
    };

}
