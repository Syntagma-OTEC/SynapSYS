#include "LinkPreviewFetcher.h"

#include <QHostAddress>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSslSocket>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

namespace synapsys::network {

namespace MessageMarkup = synapsys::utils::MessageMarkup;

namespace {
    // Entities a title or description actually uses; anything else stays as written.
    QString decodeEntities(QString s) {
        static const QRegularExpression numeric(QStringLiteral("&#(x[0-9A-Fa-f]{1,6}|[0-9]{1,7});"));
        QString out;
        int last = 0;
        auto it = numeric.globalMatch(s);

        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const QString code = m.captured(1);
            bool ok = false;
            const uint cp = code.startsWith(QLatin1Char('x')) ? code.mid(1).toUInt(&ok, 16) : code.toUInt(&ok);
            out += s.mid(last, m.capturedStart(0) - last);
            // Control characters and surrogates are not text.
            if (ok && cp >= 0x20 && cp != 0x7f && cp <= 0x10FFFF && (cp < 0xD800 || cp > 0xDFFF)) {
                const char32_t c = cp;
                out += QString::fromUcs4(&c, 1);
            }
            last = m.capturedEnd(0);
        }

        out += s.mid(last);
        out.replace(QLatin1String("&quot;"), QLatin1String("\""));
        out.replace(QLatin1String("&apos;"), QLatin1String("'"));
        out.replace(QLatin1String("&lt;"), QLatin1String("<"));
        out.replace(QLatin1String("&gt;"), QLatin1String(">"));
        out.replace(QLatin1String("&nbsp;"), QLatin1String(" "));
        out.replace(QLatin1String("&amp;"), QLatin1String("&"));
        return out.simplified();
    }

    // The pattern for one attribute, built once: a page has a meta tag for every
    // line of its head, and a pattern made per call is a compile per tag.
    const QRegularExpression& attributePattern(const QString& name) {
        const auto make = [](const char* attributeName) {
            return QRegularExpression(QStringLiteral("\\b%1\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s>]+))").arg(QLatin1String(attributeName)),
                                      QRegularExpression::CaseInsensitiveOption);
        };
        static const QRegularExpression property = make("property");
        static const QRegularExpression nameAttribute = make("name");
        static const QRegularExpression content = make("content");

        if (name == QLatin1String("property")) return property;
        if (name == QLatin1String("name")) return nameAttribute;
        return content;
    }

    // The text of the first <title>, found by search rather than by a pattern
    // that rescans the page for every opener left without a closer.
    QString titleOf(const QString& page) {
        const QLatin1String opener("<title");
        for (qsizetype open = page.indexOf(opener, 0, Qt::CaseInsensitive); open >= 0;
             open = page.indexOf(opener, open + opener.size(), Qt::CaseInsensitive)) {
            // "<title" has to be the whole tag name, as \b made it.
            const qsizetype after = open + opener.size();
            if (after < page.size() && (page.at(after).isLetterOrNumber() || page.at(after) == QLatin1Char('_'))) continue;

            const qsizetype tagEnd = page.indexOf(QLatin1Char('>'), after);
            if (tagEnd < 0) return {};

            const qsizetype close = page.indexOf(QLatin1String("</title"), tagEnd + 1, Qt::CaseInsensitive);
            if (close < 0) return {};
            return page.mid(tagEnd + 1, close - tagEnd - 1);
        }
        return {};
    }

    // One attribute of one tag, quoted either way or not at all.
    QString attribute(const QString& tag, const QString& name) {
        const QRegularExpressionMatch m = attributePattern(name).match(tag);
        if (!m.hasMatch()) return {};
        for (int i = 1; i <= 3; ++i) if (m.capturedLength(i) > 0) return m.captured(i);
        return {};
    }
}

LinkPreviewFetcher::LinkPreviewFetcher(QObject* parent)
    : QObject(parent), net_(new QNetworkAccessManager(this))
{
    // Nothing kept between fetches: a preview is not a browsing session.
    net_->setCookieJar(nullptr);
    net_->setCache(nullptr);
    net_->setStrictTransportSecurityEnabled(true);
}

bool LinkPreviewFetcher::isPublicAddress(const QHostAddress& given) {
    // IPv4 written as IPv6 (::ffff:10.0.0.1) is judged as the IPv4 it is.
    QHostAddress address = given;
    bool v4 = false;
    const quint32 asV4 = given.toIPv4Address(&v4);
    if (v4) address = QHostAddress(asV4);

    return !(address.isLoopback() || address.isLinkLocal() || address.isSiteLocal() || address.isUniqueLocalUnicast()
             || address.isMulticast() || address.isBroadcast() || address.isNull()
             || address.isInSubnet(QHostAddress(QStringLiteral("10.0.0.0")), 8)
             || address.isInSubnet(QHostAddress(QStringLiteral("172.16.0.0")), 12)
             || address.isInSubnet(QHostAddress(QStringLiteral("192.168.0.0")), 16)
             || address.isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10)
             || address.isInSubnet(QHostAddress(QStringLiteral("0.0.0.0")), 8));
}

bool LinkPreviewFetcher::isPublicHost(const QString& rawHost) {
    const QString host = rawHost.trimmed().toLower();
    if (host.isEmpty()) return false;

    QHostAddress address;
    if (address.setAddress(host.startsWith(QLatin1Char('[')) ? host.mid(1, host.size() - 2) : host))
        return isPublicAddress(address);

    // A single label, or a name only a local network resolves.
    if (!host.contains(QLatin1Char('.'))) return false;
    for (const char* local : { ".local", ".localhost", ".lan", ".home", ".internal", ".intranet", ".corp", ".home.arpa" })
        if (host.endsWith(QLatin1String(local))) return false;
    return host != QLatin1String("localhost");
}

bool LinkPreviewFetcher::mayFollow(const QUrl& to) {
    return to.isValid() && to.scheme() == QLatin1String("https") && isPublicHost(to.host());
}

QNetworkReply* LinkPreviewFetcher::get(const QUrl& url) {
    QNetworkRequest request(url);
    // Redirects come back here rather than being followed: where they lead
    // is resolved and checked like the first host before it is asked.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setTransferTimeout(kTimeoutMs);

    // Honest about what it is; many sites only send their preview tags to a named agent.
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (compatible; SynapSYS link preview)"));
    request.setRawHeader("Accept-Language", "en");
    return net_->get(request);
}

void LinkPreviewFetcher::resolveThen(const QUrl& url, std::function<void()> go, std::function<void()> refuse) {
    // An address in the link was judged with its name already.
    if (QHostAddress literal; literal.setAddress(url.host())) {
        go();
        return;
    }

    // A public name can still point at this machine or the local network.
    // Every address it has must be public; the connection then makes its
    // own lookup, so a name that changes its answer in between is not
    // caught, only one that gives a local answer here.
    const quint64 generation = generation_;
    lookupId_ = QHostInfo::lookupHost(url.host(), this, [this, generation, go = std::move(go), refuse = std::move(refuse)](const QHostInfo& info) {
        if (generation != generation_) return;
        lookupId_ = -1;

        bool ok = info.error() == QHostInfo::NoError && !info.addresses().isEmpty();
        for (const QHostAddress& address : info.addresses()) ok = ok && isPublicAddress(address);

        if (ok) go();
        else refuse();
    });
}

void LinkPreviewFetcher::cancel() {
    ++generation_;
    if (lookupId_ != -1) QHostInfo::abortHostLookup(lookupId_);
    lookupId_ = -1;

    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
    }

    reply_ = nullptr;
    link_.clear();
    pending_ = {};
    page_.clear();
    pageCut_ = false;
}

void LinkPreviewFetcher::fail() {
    const QString link = link_;
    link_.clear();
    pending_ = {};
    emit failed(link);
}

void LinkPreviewFetcher::finish(const QByteArray& image) {
    const QString link = link_;
    const auto preview = pending_;
    link_.clear();
    pending_ = {};
    emit ready(link, preview, image);
}

void LinkPreviewFetcher::fetch(const QString& link) {
    cancel();

    const QUrl url(link);
    if (!mayFollow(url) || !QSslSocket::supportsSsl()) {
        QMetaObject::invokeMethod(this, [this, link] { emit failed(link); }, Qt::QueuedConnection);
        return;
    }

    link_ = link;
    requestPage(url, kMaxRedirects);
}

void LinkPreviewFetcher::requestPage(const QUrl& url, int redirectsLeft) {
    resolveThen(url, [this, url, redirectsLeft] {
        QNetworkReply* reply = get(url);
        reply_ = reply;
        page_.clear();
        pageCut_ = false;

        // Stopped once its head has ended, or it has said more than a head could need.
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
            if (reply != reply_ || pageCut_) return;
            const qsizetype from = std::max<qsizetype>(0, page_.size() - 6);
            page_ += reply->read(kMaxPageBytes - page_.size());
            const bool headDone = page_.indexOf("</head", from) >= 0 || page_.indexOf("</HEAD", from) >= 0;
            if (headDone || page_.size() >= kMaxPageBytes) {
                pageCut_ = true;
                reply->abort();
            }
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, redirectsLeft] { onPage(reply, redirectsLeft); });
    }, [this] { fail(); });
}

void LinkPreviewFetcher::onPage(QNetworkReply* reply, int redirectsLeft) {
    reply->deleteLater();
    if (reply != reply_) return;
    reply_ = nullptr;

    // A redirect is followed only as far as a first link would be.
    const QUrl target = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    if (target.isValid()) {
        const QUrl to = reply->url().resolved(target);
        if (redirectsLeft <= 0 || !mayFollow(to)) fail();
        else requestPage(to, redirectsLeft - 1);
        return;
    }

    const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    if (!pageCut_) page_ += reply->read(kMaxPageBytes - page_.size());
    const QByteArray html = page_;
    const bool usable = (pageCut_ || reply->error() == QNetworkReply::NoError) && type.contains(QLatin1String("html"));
    page_.clear();
    pageCut_ = false;

    if (!usable) {
        fail();
        return;
    }

    // Read on a worker: the page is the server of a link someone else chose.
    // A fetch dropped meanwhile is told apart by its generation.
    struct Parsed {
        MessageMarkup::LinkPreview preview;
        QUrl image;
    };
    const quint64 generation = generation_;
    const QUrl pageUrl = reply->url();
    auto* watcher = new QFutureWatcher<Parsed>(this);
    connect(watcher, &QFutureWatcher<Parsed>::finished, this, [this, watcher, generation] {
        const Parsed parsed = watcher->future().result();
        watcher->deleteLater();
        if (generation != generation_) return;

        pending_ = parsed.preview;
        pending_.url = link_;

        if (!pending_.isValid()) {
            fail();
            return;
        }

        if (parsed.image.isEmpty()) finish(QByteArray());
        else requestImage(parsed.image, kMaxRedirects);
    });
    watcher->setFuture(QtConcurrent::run([html, pageUrl] {
        Parsed parsed;
        parsed.preview = parse(html, pageUrl, &parsed.image);
        return parsed;
    }));
}

void LinkPreviewFetcher::requestImage(const QUrl& url, int redirectsLeft) {
    // A card without its picture is still a card.
    resolveThen(url, [this, url, redirectsLeft] {
        QNetworkReply* image = get(url);
        reply_ = image;
        connect(image, &QNetworkReply::downloadProgress, this, [image](qint64 received, qint64 total) {
            if (received > kMaxImageBytes || total > kMaxImageBytes) image->abort();
        });
        connect(image, &QNetworkReply::finished, this, [this, image, redirectsLeft] { onImage(image, redirectsLeft); });
    }, [this] { finish(QByteArray()); });
}

void LinkPreviewFetcher::onImage(QNetworkReply* reply, int redirectsLeft) {
    reply->deleteLater();
    if (reply != reply_) return;
    reply_ = nullptr;

    const QUrl target = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    if (target.isValid()) {
        const QUrl to = reply->url().resolved(target);
        if (redirectsLeft <= 0 || !mayFollow(to)) finish(QByteArray());
        else requestImage(to, redirectsLeft - 1);
        return;
    }

    QByteArray bytes;
    const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    if (reply->error() == QNetworkReply::NoError && type.startsWith(QLatin1String("image/")))
        bytes = reply->readAll().left(kMaxImageBytes);
    finish(bytes);
}

MessageMarkup::LinkPreview LinkPreviewFetcher::parse(const QByteArray& html, const QUrl& pageUrl, QUrl* imageUrl) {
    // Read as UTF-8, which is what nearly every page is and what the tags
    // that matter are written in; a stray byte only spoils its own character.
    // Only the head, as far as it was read: what is wanted is there, and a page
    // that is all tags is not read to its end.
    QString page = QString::fromUtf8(html.left(kMaxParseBytes));
    if (const qsizetype headEnd = page.indexOf(QLatin1String("</head"), 0, Qt::CaseInsensitive); headEnd >= 0)
        page.truncate(headEnd);

    MessageMarkup::LinkPreview p;
    QString ogTitle, ogDescription, ogSite, ogImage, twitterTitle, twitterDescription, twitterImage, description;

    // Each tag once, from its opener to the next '>': one pass over the head whatever it holds,
    // a tag longer than any real one passed over, and no more of them than a real head has.
    constexpr qsizetype kMaxTagChars = 8000;
    const QLatin1String opener("<meta");
    int tags = 0;
    for (qsizetype at = page.indexOf(opener, 0, Qt::CaseInsensitive); at >= 0 && tags < kMaxMetaTags;
         at = page.indexOf(opener, at, Qt::CaseInsensitive)) {
        const qsizetype after = at + opener.size();
        const qsizetype end = page.indexOf(QLatin1Char('>'), after);
        if (end < 0) break;
        const bool whole = after < page.size() && !page.at(after).isLetterOrNumber() && page.at(after) != QLatin1Char('_');
        const qsizetype from = at;
        at = end + 1;
        if (!whole || end - from > kMaxTagChars) continue;
        ++tags;

        const QString tag = page.mid(from, end - from + 1);
        const QString key = (attribute(tag, QStringLiteral("property")) + attribute(tag, QStringLiteral("name"))).toLower().trimmed();
        const QString content = attribute(tag, QStringLiteral("content"));
        if (content.isEmpty()) continue;

        if (key == QLatin1String("og:title") && ogTitle.isEmpty()) ogTitle = content;
        else if (key == QLatin1String("og:description") && ogDescription.isEmpty()) ogDescription = content;
        else if (key == QLatin1String("og:site_name") && ogSite.isEmpty()) ogSite = content;
        else if ((key == QLatin1String("og:image") || key == QLatin1String("og:image:secure_url")) && ogImage.isEmpty()) ogImage = content;
        else if (key == QLatin1String("twitter:title") && twitterTitle.isEmpty()) twitterTitle = content;
        else if (key == QLatin1String("twitter:description") && twitterDescription.isEmpty()) twitterDescription = content;
        else if (key == QLatin1String("twitter:image") && twitterImage.isEmpty()) twitterImage = content;
        else if (key == QLatin1String("description") && description.isEmpty()) description = content;
    }

    const QString pageTitle = titleOf(page);

    auto pick = [](std::initializer_list<QString> options) {
        for (const QString& o : options) if (!o.trimmed().isEmpty()) return o;
        return QString();
    };

    p.title = decodeEntities(pick({ ogTitle, twitterTitle, pageTitle })).left(MessageMarkup::kPreviewTitleMax);
    p.description = decodeEntities(pick({ ogDescription, twitterDescription, description })).left(MessageMarkup::kPreviewDescriptionMax);

    QString host = pageUrl.host();
    if (host.startsWith(QLatin1String("www."))) host = host.mid(4);
    p.site = decodeEntities(pick({ ogSite, host })).left(MessageMarkup::kPreviewSiteMax);

    if (imageUrl) {
        *imageUrl = QUrl();
        const QString raw = decodeEntities(pick({ ogImage, twitterImage }));
        if (!raw.isEmpty()) {
            const QUrl resolved = pageUrl.resolved(QUrl(raw));
            if (resolved.isValid() && resolved.scheme() == QLatin1String("https") && isPublicHost(resolved.host()))
                *imageUrl = resolved;
        }
    }

    return p;
}

}
