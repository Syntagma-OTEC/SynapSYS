#include "FileCrypto.h"

#include <sodium.h>

#include <algorithm>
#include <cstring>

namespace synapsys::crypto {

namespace {
    constexpr char kDomain[] = "SynapSYS file v1";
    constexpr int kSealedSegment = FileCrypto::kSegmentBytes + FileCrypto::kTagBytes;

    static_assert(sizeof(kDomain) - 1 == 16, "the domain is 16 bytes, the associated data 17");
    static_assert(crypto_aead_xchacha20poly1305_ietf_ABYTES == FileCrypto::kTagBytes);
    static_assert(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES == FileCrypto::kPrefixBytes + 8);
    static_assert(crypto_aead_xchacha20poly1305_ietf_KEYBYTES == FileCrypto::kKeyBytes);

    void nonceFor(const QByteArray& prefix, quint64 index, unsigned char* nonce) {
        std::memcpy(nonce, prefix.constData(), FileCrypto::kPrefixBytes);
        for (int i = 0; i < 8; ++i) nonce[FileCrypto::kPrefixBytes + i] = static_cast<unsigned char>(index >> (8 * i));
    }

    void adFor(bool last, unsigned char* ad) {
        std::memcpy(ad, kDomain, 16);
        ad[16] = last ? 1 : 0;
    }

    /** @brief Reads exactly @p n bytes, or fails. */
    bool readExactly(QIODevice& in, char* to, qint64 n) {
        qint64 got = 0;
        while (got < n) {
            const qint64 r = in.read(to + got, n - got);
            if (r <= 0) return false;
            got += r;
        }
        return true;
    }

    bool writeAll(QIODevice& out, const char* from, qint64 n) {
        qint64 put = 0;
        while (put < n) {
            const qint64 w = out.write(from + put, n - put);
            if (w <= 0) return false;
            put += w;
        }
        return true;
    }
}

QByteArray FileCrypto::newKey() {
    QByteArray key(kKeyBytes, Qt::Uninitialized);
    crypto_aead_xchacha20poly1305_ietf_keygen(reinterpret_cast<unsigned char*>(key.data()));
    return key;
}

qint64 FileCrypto::segmentCount(qint64 plainSize) {
    return std::max<qint64>(1, (plainSize + kSegmentBytes - 1) / kSegmentBytes);
}

qint64 FileCrypto::sealedSize(qint64 plainSize) {
    return kPrefixBytes + segmentCount(plainSize) * kTagBytes + plainSize;
}

qint64 FileCrypto::plainSize(qint64 sealedSize) {
    const qint64 body = sealedSize - kPrefixBytes;
    if (body < kTagBytes) return -1;

    const qint64 full = body / kSealedSegment;
    const qint64 rest = body % kSealedSegment;
    if (rest == 0) return full * kSegmentBytes;

    // A short last segment still carries its tag; an empty one only ever
    // stands for an empty file, so anything else is not a blob seal() made.
    if (rest < kTagBytes || (rest == kTagBytes && full > 0)) return -1;
    return full * kSegmentBytes + (rest - kTagBytes);
}

bool FileCrypto::openSegment(const QByteArray& sealed, const QByteArray& prefix, quint64 index, bool last,
                             const QByteArray& key, QByteArray& plain) {
    if (sealed.size() < kTagBytes || prefix.size() != kPrefixBytes || key.size() != kKeyBytes) return false;

    unsigned char nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    unsigned char ad[17];
    nonceFor(prefix, index, nonce);
    adFor(last, ad);

    plain.resize(sealed.size() - kTagBytes);
    unsigned long long length = 0;
    const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
        reinterpret_cast<unsigned char*>(plain.data()), &length, nullptr,
        reinterpret_cast<const unsigned char*>(sealed.constData()), static_cast<unsigned long long>(sealed.size()),
        ad, sizeof(ad), nonce, reinterpret_cast<const unsigned char*>(key.constData()));
    if (rc != 0) {
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        plain.clear();
        return false;
    }

    plain.resize(static_cast<qsizetype>(length));
    return true;
}

bool FileCrypto::seal(QIODevice& in, qint64 plainSize, QIODevice& out, const QByteArray& key, const Progress& progress) {
    if (key.size() != kKeyBytes || plainSize < 0) return false;

    QByteArray prefix(kPrefixBytes, Qt::Uninitialized);
    randombytes_buf(prefix.data(), kPrefixBytes);
    if (!writeAll(out, prefix.constData(), kPrefixBytes)) return false;

    const qint64 count = segmentCount(plainSize);
    QByteArray plain(kSegmentBytes, Qt::Uninitialized);
    QByteArray sealed(kSealedSegment, Qt::Uninitialized);
    unsigned char nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    unsigned char ad[17];
    qint64 done = 0;

    for (qint64 i = 0; i < count; ++i) {
        const qint64 n = std::min<qint64>(kSegmentBytes, plainSize - done);
        if (n > 0 && !readExactly(in, plain.data(), n)) return false;

        nonceFor(prefix, static_cast<quint64>(i), nonce);
        adFor(i == count - 1, ad);

        unsigned long long length = 0;
        crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char*>(sealed.data()), &length,
            reinterpret_cast<const unsigned char*>(plain.constData()), static_cast<unsigned long long>(n),
            ad, sizeof(ad), nullptr, nonce, reinterpret_cast<const unsigned char*>(key.constData()));
        if (!writeAll(out, sealed.constData(), static_cast<qint64>(length))) return false;
        done += n;
        if (progress && !progress(done, plainSize)) return false;
    }

    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    return true;
}

bool FileCrypto::open(QIODevice& in, QIODevice& out, const QByteArray& key, const Progress& progress) {
    const qint64 total = plainSize(in.size() - in.pos());
    if (total < 0 || key.size() != kKeyBytes) return false;

    QByteArray prefix(kPrefixBytes, Qt::Uninitialized);
    if (!readExactly(in, prefix.data(), kPrefixBytes)) return false;

    const qint64 count = segmentCount(total);
    QByteArray sealed;
    QByteArray plain;
    qint64 done = 0;

    for (qint64 i = 0; i < count; ++i) {
        const qint64 n = std::min<qint64>(kSegmentBytes, total - done);
        sealed.resize(n + kTagBytes);
        if (!readExactly(in, sealed.data(), sealed.size())) return false;
        if (!openSegment(sealed, prefix, static_cast<quint64>(i), i == count - 1, key, plain)) return false;
        const bool written = writeAll(out, plain.constData(), plain.size());
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        if (!written) return false;
        done += n;
        if (progress && !progress(done, total)) return false;
    }
    return true;
}

SealedFileReader::SealedFileReader(const QString& path, const QByteArray& key, QObject* parent)
    : QIODevice(parent), file_(path), key_(key) {}

bool SealedFileReader::open(OpenMode mode) {
    if ((mode & ~QIODevice::Unbuffered) != QIODevice::ReadOnly) return false;
    if (!file_.open(QIODevice::ReadOnly)) return false;

    plainSize_ = FileCrypto::plainSize(file_.size());
    prefix_ = file_.read(FileCrypto::kPrefixBytes);
    if (plainSize_ < 0 || prefix_.size() != FileCrypto::kPrefixBytes) {
        file_.close();
        return false;
    }

    segments_ = FileCrypto::segmentCount(plainSize_);
    loaded_ = -1;

    // The last segment first: if it opens, the blob is whole and under this key.
    if (!load(segments_ - 1)) {
        file_.close();
        return false;
    }

    return QIODevice::open(mode | QIODevice::Unbuffered);
}

void SealedFileReader::close() {
    if (!plain_.isEmpty()) sodium_memzero(plain_.data(), static_cast<size_t>(plain_.size()));
    plain_.clear();
    loaded_ = -1;
    file_.close();
    QIODevice::close();
}

bool SealedFileReader::seek(qint64 pos) {
    if (pos < 0 || pos > plainSize_) return false;
    return QIODevice::seek(pos);
}

bool SealedFileReader::load(qint64 index) {
    if (index == loaded_) return true;

    const qint64 offset = FileCrypto::kPrefixBytes
                        + index * (FileCrypto::kSegmentBytes + FileCrypto::kTagBytes);
    const qint64 n = std::min<qint64>(FileCrypto::kSegmentBytes, plainSize_ - index * FileCrypto::kSegmentBytes);

    if (!file_.seek(offset)) return false;
    const QByteArray sealed = file_.read(n + FileCrypto::kTagBytes);
    if (sealed.size() != n + FileCrypto::kTagBytes) return false;

    if (!FileCrypto::openSegment(sealed, prefix_, static_cast<quint64>(index), index == segments_ - 1, key_, plain_)) {
        loaded_ = -1;
        return false;
    }

    loaded_ = index;
    return true;
}

qint64 SealedFileReader::readData(char* data, qint64 maxSize) {
    qint64 at = pos();
    qint64 copied = 0;

    while (copied < maxSize && at < plainSize_) {
        const qint64 index = at / FileCrypto::kSegmentBytes;
        if (!load(index)) {
            setErrorString(QStringLiteral("a segment of the sealed file does not open"));
            return copied > 0 ? copied : -1;
        }

        const qint64 within = at - index * FileCrypto::kSegmentBytes;
        const qint64 n = std::min<qint64>(maxSize - copied, plain_.size() - within);
        std::memcpy(data + copied, plain_.constData() + within, static_cast<size_t>(n));
        copied += n;
        at += n;
    }
    return copied;
}

qint64 SealedFileReader::writeData(const char*, qint64) {
    return -1;
}

}
