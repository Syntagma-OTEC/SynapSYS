/**
 * @file LinkPreviewFetcher.h
 * @brief Fetches what a link preview shows, on the sender's side only.
 * @author SashexSRB
 *
 * Only the person sharing a link contacts its site; readers get the preview
 * inside the message and never touch it. The fetch is kept small and dull on
 * purpose: https only, no cookies, no referrer, a few redirects that must stay
 * https, a size and a time limit, and nothing from the page run or rendered.
 * Every host, the first and each one redirected to, has to be public by name
 * and by every address it resolves to before it is asked anything.
 * Of the page only a handful of tags are read (og:title, og:description,
 * og:image, og:site_name and <title>), as plain text.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include <functional>

class QHostAddress;
class QNetworkAccessManager;
class QNetworkReply;

namespace synapsys::network {

    /**
     * @class LinkPreviewFetcher
     * @brief One preview at a time: a new fetch drops the one before it.
     */
    class LinkPreviewFetcher : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Most of a page that is read, enough for its head: some sites put megabytes of script
         *        in theirs before the preview's tags. Reading stops at the head's end.
         */
        static constexpr qint64 kMaxPageBytes = 2 * 1024 * 1024;

        /** @brief How much of a page is read for its tags: its head, as far as it was read. */
        static constexpr qsizetype kMaxParseBytes = kMaxPageBytes;

        /** @brief Most tags looked at in a head: the preview's are among the first of any real page's. */
        static constexpr int kMaxMetaTags = 2000;

        /** @brief Largest picture taken. */
        static constexpr qint64 kMaxImageBytes = 5 * 1024 * 1024;

        /** @brief How long one request may take, in milliseconds. */
        static constexpr int kTimeoutMs = 8000;

        /** @brief Most redirects followed for a page, and again for its picture. */
        static constexpr int kMaxRedirects = 3;

        /**
         * @brief Builds the fetcher, with a network manager of its own.
         * @param parent Qt parent object.
         */
        explicit LinkPreviewFetcher(QObject* parent = nullptr);

        /**
         * @brief Starts fetching a link's preview, dropping any fetch in flight.
         * @param link An https link.
         */
        void fetch(const QString& link);

        /** @brief Drops the fetch in flight, if any; nothing is reported for it. */
        void cancel();

        /**
         * @brief Whether a host may be asked for a preview at all.
         *
         * Not an address on this machine or the local network, and not a
         * name that only means something there: a preview of the router's
         * login page has no business in a message.
         *
         * @param host The host, as the link names it.
         * @return false for anything local.
         */
        static bool isPublicHost(const QString& host);

        /**
         * @brief Whether an address is on the internet at large.
         *
         * Not loopback, link-local, private, shared (100.64/10), unique
         * local, multicast or unspecified, IPv4 written as IPv6 included.
         *
         * @param address The address.
         * @return false for anything local.
         */
        static bool isPublicAddress(const QHostAddress& address);

        /**
         * @brief Reads the preview out of a page's HTML.
         * @param html The page, or the start of it; only the first kMaxParseBytes, up to its head's end, are read.
         * @param pageUrl Where it came from, for the site's host and relative image links.
         * @param imageUrl Receives the picture's https address, empty for none.
         * @return The preview, without an image id.
         */
        static utils::MessageMarkup::LinkPreview parse(const QByteArray& html, const QUrl& pageUrl, QUrl* imageUrl);

    signals:
        /**
         * @brief A preview is ready.
         * @param link The link it is for, as it was asked for.
         * @param preview What to show, without an image id.
         * @param image The picture's bytes as the site sent them; empty for none.
         */
        void ready(const QString& link, const synapsys::utils::MessageMarkup::LinkPreview& preview, const QByteArray& image);

        /**
         * @brief There is nothing to show for a link.
         * @param link The link.
         */
        void failed(const QString& link);

    private:
        /** @brief Makes a request with the fetch's rules applied; redirects come back to be checked. */
        QNetworkReply* get(const QUrl& url);

        /**
         * @brief Runs @p go once every address the url's host has is public, @p refuse otherwise.
         *
         * Answered later, or not at all if the fetch was dropped meanwhile.
         */
        void resolveThen(const QUrl& url, std::function<void()> go, std::function<void()> refuse);

        /** @brief Whether a redirect may be followed: https, and a public name. */
        static bool mayFollow(const QUrl& to);

        /** @brief Asks for the page, once its host is known to be public. */
        void requestPage(const QUrl& url, int redirectsLeft);

        /** @brief Asks for the picture, once its host is known to be public. */
        void requestImage(const QUrl& url, int redirectsLeft);

        /** @brief The page arrived, whole or cut at the limit, or a redirect did. */
        void onPage(QNetworkReply* reply, int redirectsLeft);

        /** @brief The picture arrived, or a redirect did, or nothing. */
        void onImage(QNetworkReply* reply, int redirectsLeft);

        /** @brief Reports the fetch in flight as failed, and ends it. */
        void fail();

        /** @brief Reports the preview in hand, with the picture if there is one, and ends the fetch. */
        void finish(const QByteArray& image);

        QNetworkAccessManager* net_;

        /** @brief The link being fetched. */
        QString link_;

        /** @brief The request in flight. */
        QPointer<QNetworkReply> reply_;

        /** @brief What the page said, while its picture is fetched. */
        utils::MessageMarkup::LinkPreview pending_;

        /** @brief The page as read so far, never more than kMaxPageBytes. */
        QByteArray page_;

        /** @brief Whether the page was cut at the limit, which is not a failure. */
        bool pageCut_ = false;

        /** @brief Changes on every cancel(), so an answer for a dropped fetch is told apart. */
        quint64 generation_ = 0;

        /** @brief The host lookup in flight, -1 for none. */
        int lookupId_ = -1;
    };

}
