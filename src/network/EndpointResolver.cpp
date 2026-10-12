#include "EndpointResolver.h"

#include <QDnsLookup>
#include <QHostAddress>

namespace synapsys::network {

EndpointResolver::EndpointResolver(QObject* parent) : QObject(parent) {
    timeout_.setSingleShot(true);

    // No answer in time is no record: the name itself is tried.
    connect(&timeout_, &QTimer::timeout, this, [this] {
        serviceAnswered(ticket_, {});
    });
}

EndpointResolver::~EndpointResolver() {
    cancel();
}

void EndpointResolver::resolve(const QString& host, quint16 port, Done done) {
    cancel();

    host_ = host;
    done_ = std::move(done);

    // A port given is the one to use, and an IP address has no records.
    if (port != 0) {
        finish({ Endpoint{ host, port } });
        return;
    }
    if (!QHostAddress(host).isNull()) {
        finish({ Endpoint{ host, ServerAddress::kDefaultPort } });
        return;
    }

    timeout_.start(kLookupTimeoutMs);
    lookUpService(serviceRecordName(host), ticket_);
}

void EndpointResolver::cancel() {
    ++ticket_;
    done_ = nullptr;
    timeout_.stop();
    dropLookup();
}

void EndpointResolver::dropLookup() {
    if (!lookup_) return;

    // Disconnected first: aborting reports the lookup finished, there and then.
    lookup_->disconnect(this);
    lookup_->abort();
    lookup_->deleteLater();
    lookup_ = nullptr;
}

void EndpointResolver::lookUpService(const QString& name, quint64 ticket) {
    auto* lookup = new QDnsLookup(QDnsLookup::SRV, name, this);
    lookup_ = lookup;

    connect(lookup, &QDnsLookup::finished, this, [this, lookup, ticket] {
        // Any failure, a name with no records included, comes to the same:
        // none to follow.
        QList<ServiceRecord> records;
        if (lookup->error() == QDnsLookup::NoError) {
            const auto answered = lookup->serviceRecords();
            for (int i = 0; i < answered.size() && i < kMaxServiceRecords; ++i) {
                const auto& r = answered.at(i);
                records.append(ServiceRecord{ r.target(), r.port(), r.priority(), r.weight() });
            }
        }

        if (lookup_ == lookup) lookup_ = nullptr;
        lookup->deleteLater();
        serviceAnswered(ticket, records);
    });

    lookup->lookup();
}

void EndpointResolver::serviceAnswered(quint64 ticket, const QList<ServiceRecord>& records) {
    if (ticket != ticket_ || !done_) return;
    timeout_.stop();

    const ServiceAnswer answer = orderServiceRecords(records);

    // Records, or a domain saying it has none to offer, are followed as they
    // are; with neither, the name itself on the default port, as before.
    if (!answer.endpoints.isEmpty() || answer.declined) {
        finish(answer.endpoints);
        return;
    }

    finish({ Endpoint{ host_, ServerAddress::kDefaultPort } });
}

void EndpointResolver::finish(const QList<Endpoint>& endpoints) {
    timeout_.stop();
    ++ticket_;
    dropLookup();

    // Taken first: the caller may start the next resolution from inside it.
    Done done = std::move(done_);
    done_ = nullptr;
    if (done) done(endpoints);
}

}
