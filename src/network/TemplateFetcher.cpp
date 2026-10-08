#include "TemplateFetcher.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QUrl>

#include <algorithm>

namespace synapsys::network {

namespace {
    /**
     * @brief Where the template service answers a code with its JSON, newest version first.
     *
     * Nothing else is ever asked: a code is appended to one of these, and
     * that is the whole address.
     */
    const QStringList& serviceEndpoints() {
        static const QStringList endpoints = {
            QStringLiteral("https://discord.com/api/v10/guilds/templates/"),
            QStringLiteral("https://discord.com/api/v9/guilds/templates/"),
        };
        return endpoints;
    }

    /** @return Whether @p s can be a code: 2 to 32 ASCII letters and digits, so it can only ever be one path segment. */
    bool isCode(const QString& s) {
        if (s.size() < 2 || s.size() > 32) return false;
        for (const QChar c : s) {
            const bool letter = (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'));
            const bool digit = c >= QLatin1Char('0') && c <= QLatin1Char('9');
            if (!letter && !digit) return false;
        }
        return true;
    }

    /** @brief How long a wait the service may ask for is believed, in seconds. */
    constexpr int kMaxRetryAfter = 3600;
}

TemplateFetcher::TemplateFetcher(QObject* parent)
    : QObject(parent), endpoints_(serviceEndpoints()) {
    init();
}

TemplateFetcher::TemplateFetcher(const QStringList& endpoints, int timeoutMs, QObject* parent)
    : QObject(parent), endpoints_(endpoints), timeoutMs_(timeoutMs), testing_(true) {
    init();
}

void TemplateFetcher::init() {
    // A manager of its own: nothing the rest of the client keeps reaches this request.
    net_ = new QNetworkAccessManager(this);
    net_->setCookieJar(nullptr);
}

std::optional<QString> TemplateFetcher::codeFrom(const QString& text) {
    QString s = text.trimmed();
    if (s.isEmpty() || s.size() > kMaxInputChars) return std::nullopt;

    // A link's last part, without what may follow it; a code alone is its own last part.
    for (const QChar stop : { QLatin1Char('?'), QLatin1Char('#') }) {
        const qsizetype at = s.indexOf(stop);
        if (at >= 0) s.truncate(at);
    }
    while (s.endsWith(QLatin1Char('/'))) s.chop(1);
    s = s.mid(s.lastIndexOf(QLatin1Char('/')) + 1);

    return isCode(s) ? std::optional<QString>(s) : std::nullopt;
}

void TemplateFetcher::fetch(const QString& code) {
    cancel();

    // Checked again here: whatever reaches this becomes part of an address.
    if (!isCode(code)) {
        emit failed(Failure::NotFound, 0);
        return;
    }
    if (!testing_ && !QSslSocket::supportsSsl()) {
        emit failed(Failure::Unreachable, 0);
        return;
    }

    code_ = code;
    asked_ = 0;
    notFound_ = 0;
    ask(0);
}

void TemplateFetcher::cancel() {
    if (!reply_) return;

    QNetworkReply* reply = reply_;
    reply_ = nullptr;
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
}

void TemplateFetcher::ask(int index) {
    if (index >= endpoints_.size()) {
        // Every address that was asked had no such template: it is the code, not the service.
        const bool unknown = asked_ > 0 && notFound_ == asked_;
        emit failed(unknown ? Failure::NotFound : Failure::Unreachable, 0);
        return;
    }

    // https only; plain http to this machine for tests alone.
    const QUrl url(endpoints_[index] + code_);
    const bool secure = url.scheme() == QLatin1String("https");
    const bool local = testing_ && url.scheme() == QLatin1String("http") && url.host() == QLatin1String("127.0.0.1");
    if (!url.isValid() || !(secure || local)) {
        ask(index + 1);
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(timeoutMs_);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SynapSYS (template import)"));
    request.setRawHeader("Accept", "application/json");

    if (secure) {
        QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
        tls.setProtocol(QSsl::TlsV1_2OrLater);
        tls.setPeerVerifyMode(QSslSocket::VerifyPeer);
        request.setSslConfiguration(tls);
    }

    body_.clear();
    tooLarge_ = false;
    ++asked_;

    QNetworkReply* reply = net_->get(request);
    reply_ = reply;

    // Refused by its stated length when it states one, and counted as it
    // arrives either way: what an answer says of itself is not trusted.
    connect(reply, &QNetworkReply::metaDataChanged, this, [this, reply] {
        const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
        if (reply == reply_ && length.isValid() && length.toLongLong() > kMaxBytes) {
            tooLarge_ = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (reply != reply_ || tooLarge_) return;
        body_ += reply->read(kMaxBytes + 1 - body_.size());
        if (body_.size() > kMaxBytes) {
            tooLarge_ = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, index] { answered(reply, index); });
}

void TemplateFetcher::answered(QNetworkReply* reply, int index) {
    reply->deleteLater();
    if (reply != reply_) return;
    reply_ = nullptr;

    // A reply that timed out or was cut is closed: nothing more to read from it.
    if (!tooLarge_ && reply->isOpen()) {
        body_ += reply->read(kMaxBytes + 1 - body_.size());
        tooLarge_ = body_.size() > kMaxBytes;
    }
    if (tooLarge_) {
        body_.clear();
        emit failed(Failure::TooLarge, 0);
        return;
    }

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    // Asked to wait: said at once, and nothing else is asked meanwhile.
    if (status == 429) {
        const int wait = std::clamp(reply->rawHeader("Retry-After").trimmed().toInt(), 0, kMaxRetryAfter);
        emit failed(Failure::Busy, wait);
        return;
    }

    const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString();
    if (status == 200 && reply->error() == QNetworkReply::NoError && type.startsWith(QLatin1String("application/json"), Qt::CaseInsensitive)) {
        emit fetched(body_);
        body_.clear();
        return;
    }

    // Anything else, a redirect among it and no answer at all, goes to the next address.
    if (status == 404) ++notFound_;
    body_.clear();
    ask(index + 1);
}

}
