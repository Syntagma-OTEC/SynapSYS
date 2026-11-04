#include "AudioSource.h"

#include "AudioSniff.h"

#include <QIODevice>

#include <algorithm>

namespace synapsys::utils::AudioSource {

namespace {
    /**
     * @brief A stretch of another device, read as a whole one.
     *
     * Position 0 here is @p from there; the end here is @p to there. Nothing
     * outside the stretch can be read through it.
     */
    class Stretch : public QIODevice {
    public:
        Stretch(QIODevice* inner, qint64 from, qint64 to, QObject* parent)
            : QIODevice(parent), inner_(inner), from_(from), to_(to) {}

        bool isSequential() const override { return false; }
        qint64 size() const override { return to_ - from_; }

        bool seek(qint64 pos) override {
            if (pos < 0 || pos > size() || !inner_->seek(from_ + pos)) return false;
            return QIODevice::seek(pos);
        }

    protected:
        qint64 readData(char* data, qint64 maxSize) override {
            const qint64 left = size() - pos();
            if (left <= 0) return 0;
            if (inner_->pos() != from_ + pos() && !inner_->seek(from_ + pos())) return -1;
            return inner_->read(data, std::min(maxSize, left));
        }

        qint64 writeData(const char*, qint64) override { return -1; }

    private:
        QIODevice* inner_;
        qint64 from_;
        qint64 to_;
    };
}

Opened open(QIODevice* reader, QObject* parent) {
    if (!reader || !reader->isOpen() || reader->isSequential() || !reader->seek(0)) return {};
    const qint64 size = reader->size();

    // A tag first is skipped, if it is well formed and not the whole file.
    const qint64 skip = AudioSniff::leadingTag(reader->read(AudioSniff::kHeadBytes));
    if (skip < 0 || skip >= size || !reader->seek(skip)) return {};
    const AudioSniff::Format format = AudioSniff::format(reader->read(AudioSniff::kHeadBytes), skip > 0);
    if (format == AudioSniff::Format::Unknown) return {};

    // A tag at the end goes too: only MP3 carries one there.
    qint64 end = size;
    if (format == AudioSniff::Format::Mp3 && size - skip > AudioSniff::kTailTagBytes && reader->seek(size - AudioSniff::kTailTagBytes)
        && AudioSniff::trailingTag(reader->read(AudioSniff::kTailTagBytes)))
        end = size - AudioSniff::kTailTagBytes;

    auto* stretch = new Stretch(reader, skip, end, parent);
    if (!stretch->open(QIODevice::ReadOnly) || !stretch->seek(0)) {
        delete stretch;
        return {};
    }
    return { stretch, AudioSniff::formatHint(format) };
}

}
