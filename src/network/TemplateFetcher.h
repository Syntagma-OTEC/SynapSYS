/**
 * @file TemplateFetcher.h
 * @brief Fetches a server template made in another app by its code, from the owner's own computer.
 * @author SashexSRB
 *
 * A template is shared as a link whose last part is its code. The service
 * that made it answers that code with the template's JSON, without signing
 * in. The fetch is kept as narrow as it can be:
 *
 *  - only the code is taken from what the owner pasted, and only letters and
 *    digits make one: the address asked is always the service's own, fixed
 *    here, never one that came in from outside;
 *  - https only, certificates checked, TLS 1.2 or later; no redirect is
 *    followed, no cookie sent or kept, nothing cached, no credentials;
 *  - at most kMaxBytes read, counted as they arrive whatever the answer says
 *    its length is, within a time limit;
 *  - only a 200 answer carrying JSON is taken, and what it holds then goes
 *    through templates::read() like any pasted text.
 *
 * The SynapSYS server is never involved: it never contacts the service, and
 * the service never learns its address.
 *
 * The service's address may change one day. Its versions are listed newest
 * first, and an older one is asked when a newer stops answering; pasting the
 * JSON or opening a file keeps working whatever happens to it.
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <optional>

class QNetworkAccessManager;
class QNetworkReply;

namespace synapsys::network {

    /**
     * @class TemplateFetcher
     * @brief One fetch at a time; a new one drops the one before it.
     */
    class TemplateFetcher : public QObject {
        Q_OBJECT
    public:
        /** @brief Most of an answer that is read: as much as a template file may hold. */
        static constexpr qint64 kMaxBytes = 2 * 1024 * 1024;

        /** @brief How long one request may take, in milliseconds. */
        static constexpr int kTimeoutMs = 15000;

        /** @brief Longest text a code is looked for in. */
        static constexpr int kMaxInputChars = 512;

        /** @brief Why a fetch came to nothing. */
        enum class Failure {
            NotFound,    ///< The service has no template with that code.
            Busy,        ///< The service asked to wait.
            TooLarge,    ///< The answer was larger than any template.
            Unreachable, ///< No usable answer from any of the service's addresses.
        };
        Q_ENUM(Failure)

        /** @brief Builds the fetcher, asking the template service, with a network manager of its own. */
        explicit TemplateFetcher(QObject* parent = nullptr);

        /**
         * @brief Builds a fetcher that asks other addresses: for tests only.
         *
         * Plain http is then allowed, and only to this machine.
         *
         * @param endpoints Addresses a code is appended to, in the order they are tried.
         * @param timeoutMs How long one request may take.
         * @param parent Qt parent object.
         */
        TemplateFetcher(const QStringList& endpoints, int timeoutMs, QObject* parent = nullptr);

        /**
         * @brief The template code in a link or in the code itself.
         * @param text What the owner pasted.
         * @return The code: 2 to 32 letters and digits; nothing for anything else.
         */
        static std::optional<QString> codeFrom(const QString& text);

        /**
         * @brief Starts fetching a template, dropping any fetch in flight.
         * @param code A code, as codeFrom() returns one; anything else is refused at once.
         */
        void fetch(const QString& code);

        /** @brief Drops the fetch in flight, if any; nothing is reported for it. */
        void cancel();

        /** @return Whether a fetch is in flight. */
        bool busy() const { return !reply_.isNull(); }

    signals:
        /** @brief The template's JSON, at most kMaxBytes, not yet read. */
        void fetched(const QByteArray& json);

        /**
         * @brief Nothing came of it.
         * @param why What went wrong.
         * @param retryAfterSeconds For Busy, how long the service asked to wait; 0 when it did not say.
         */
        void failed(TemplateFetcher::Failure why, int retryAfterSeconds);

    private:
        /** @brief Sets up the network manager the fetches go through. */
        void init();

        /** @brief Asks the address at @p index for the code. */
        void ask(int index);

        /** @brief What came back from the address at @p index. */
        void answered(QNetworkReply* reply, int index);

        QNetworkAccessManager* net_ = nullptr;
        QPointer<QNetworkReply> reply_;
        QStringList endpoints_;
        int timeoutMs_ = kTimeoutMs;
        bool testing_ = false;
        QString code_;
        QByteArray body_;
        bool tooLarge_ = false;
        int asked_ = 0;     ///< Addresses asked for this code.
        int notFound_ = 0;  ///< Of those, how many had no such template.
    };
}
