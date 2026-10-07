#include "LinkPreviewFetcher.h"

#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSslSocket>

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

    // One attribute of one tag, quoted either way or not at all.
    QString attribute(const QString& tag, const QString& name) {
        const QRegularExpression re(QStringLiteral("\\b%1\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s>]+))")
                                        .arg(QRegularExpression::escape(name)),
                                    QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch m = re.match(tag);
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

bool LinkPreviewFetcher::isPublicHost(const QString& rawHost) {
    const QString host = rawHost.trimmed().toLower();
    if (host.isEmpty()) return false;

    QHostAddress address;
    if (address.setAddress(host.startsWith(QLatin1Char('[')) ? host.mid(1, host.size() - 2) : host)) {
        if (address.isLoopback() || address.isLinkLocal() || address.isSiteLocal() || address.isUniqueLocalUnicast()
            || address.isMulticast() || address.isBroadcast() || address.isNull()
            || address.isInSubnet(QHostAddress(QStringLiteral("10.0.0.0")), 8)
            || address.isInSubnet(QHostAddress(QStringLiteral("172.16.0.0")), 12)
            || address.isInSubnet(QHostAddress(QStringLiteral("192.168.0.0")), 16)
            || address.isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10)
            || address.isInSubnet(QHostAddress(QStringLiteral("0.0.0.0")), 8))
            return false;
        return true;
    }

    // A single label, or a name only a local network resolves.
    if (!host.contains(QLatin1Char('.'))) return false;
    for (const char* local : { ".local", ".localhost", ".lan", ".home", ".internal", ".intranet", ".corp", ".home.arpa" })
        if (host.endsWith(QLatin1String(local))) return false;
    return host != QLatin1String("localhost");
}

QNetworkReply* LinkPreviewFetcher::get(const QUrl& url) {
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(3);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setTransferTimeout(kTimeoutMs);

    // Honest about what it is; many sites only send their preview tags to a named agent.
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (compatible; SynapSYS link preview)"));
    request.setRawHeader("Accept-Language", "en");
    return net_->get(request);
}

void LinkPreviewFetcher::cancel() {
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

void LinkPreviewFetcher::fetch(const QString& link) {
    cancel();

    const QUrl url(link);
    if (!url.isValid() || url.scheme() != QLatin1String("https") || !isPublicHost(url.host()) || !QSslSocket::supportsSsl()) {
        QMetaObject::invokeMethod(this, [this, link] { emit failed(link); }, Qt::QueuedConnection);
        return;
    }

    link_ = link;
    QNetworkReply* reply = get(url);
    reply_ = reply;

    // Stopped once a page has said more than its head could need.
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (reply != reply_ || pageCut_) return;
        page_ += reply->read(kMaxPageBytes - page_.size());
        if (page_.size() >= kMaxPageBytes) {
            pageCut_ = true;
            reply->abort();
        }
    });

    // A redirect must stay public, and https.
    connect(reply, &QNetworkReply::redirected, this, [reply](const QUrl& to) {
        if (to.scheme() != QLatin1String("https") || !isPublicHost(to.host())) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { onPage(reply); });
}

void LinkPreviewFetcher::onPage(QNetworkReply* reply) {
    reply->deleteLater();
    if (reply != reply_) return;
    reply_ = nullptr;

    const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    if (!pageCut_) page_ += reply->read(kMaxPageBytes - page_.size());
    const QByteArray html = page_;
    const bool usable = (pageCut_ || reply->error() == QNetworkReply::NoError) && type.contains(QLatin1String("html"));
    page_.clear();
    pageCut_ = false;

    if (!usable) {
        const QString link = link_;
        link_.clear();
        emit failed(link);
        return;
    }

    QUrl imageUrl;
    pending_ = parse(html, reply->url(), &imageUrl);
    pending_.url = link_;

    if (!pending_.isValid()) {
        const QString link = link_;
        link_.clear();
        pending_ = {};
        emit failed(link);
        return;
    }

    if (imageUrl.isEmpty()) {
        const QString link = link_;
        const auto preview = pending_;
        link_.clear();
        pending_ = {};
        emit ready(link, preview, QByteArray());
        return;
    }

    QNetworkReply* image = get(imageUrl);
    reply_ = image;
    connect(image, &QNetworkReply::redirected, this, [image](const QUrl& to) {
        if (to.scheme() != QLatin1String("https") || !isPublicHost(to.host())) image->abort();
    });
    connect(image, &QNetworkReply::downloadProgress, this, [image](qint64 received, qint64 total) {
        if (received > kMaxImageBytes || total > kMaxImageBytes) image->abort();
    });
    connect(image, &QNetworkReply::finished, this, [this, image] { onImage(image); });
}

void LinkPreviewFetcher::onImage(QNetworkReply* reply) {
    reply->deleteLater();
    if (reply != reply_) return;
    reply_ = nullptr;

    // A card without its picture is still a card.
    QByteArray bytes;
    const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    if (reply->error() == QNetworkReply::NoError && type.startsWith(QLatin1String("image/")))
        bytes = reply->readAll().left(kMaxImageBytes);

    const QString link = link_;
    const auto preview = pending_;
    link_.clear();
    pending_ = {};
    emit ready(link, preview, bytes);
}

MessageMarkup::LinkPreview LinkPreviewFetcher::parse(const QByteArray& html, const QUrl& pageUrl, QUrl* imageUrl) {
    // Read as UTF-8, which is what nearly every page is and what the tags
    // that matter are written in; a stray byte only spoils its own character.
    const QString page = QString::fromUtf8(html);
    MessageMarkup::LinkPreview p;
    QString ogTitle, ogDescription, ogSite, ogImage, twitterTitle, twitterDescription, twitterImage, description;

    static const QRegularExpression metaTag(QStringLiteral("<meta\\b[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    auto it = metaTag.globalMatch(page);
    while (it.hasNext()) {
        const QString tag = it.next().captured(0);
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

    static const QRegularExpression titleTag(QStringLiteral("<title\\b[^>]*>(.*?)</title>"),
                                             QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    const QString pageTitle = titleTag.match(page).captured(1);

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
