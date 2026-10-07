#include "DmTranscriptWriter.h"

#include "src/utils/AttachmentImages.h"

#include <QSaveFile>

using synapsys::utils::DmTranscriptWriter;
namespace DmTranscript = synapsys::utils::DmTranscript;
namespace MessageMarkup = synapsys::utils::MessageMarkup;
using synapsys::utils::AttachmentImages;

namespace {
    /** @brief How long images may take to arrive before the file is written without them. */
    constexpr int kImageWaitMs = 20000;
}

DmTranscriptWriter::DmTranscriptWriter(DmTranscript::Header header, QVector<DmTranscript::Entry> entries,
                                       MessageMarkup::NameForId names, QString path, QObject* parent)
    : QObject(parent), header_(std::move(header)), entries_(std::move(entries)),
      names_(std::move(names)), path_(std::move(path)) {
    for (const DmTranscript::Entry& e : entries_)
        if (!e.divider) images_ += MessageMarkup::attachments(e.text);

    deadline_.setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, [this] { tryFinish(true); });
    connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString&) { tryFinish(false); });
}

void DmTranscriptWriter::start() {
    // Asking for each file starts loading the ones not in memory.
    for (const auto& a : images_) AttachmentImages::instance().fileFor(a);
    deadline_.start(kImageWaitMs);
    tryFinish(false);
}

void DmTranscriptWriter::tryFinish(bool force) {
    if (done_) return;

    if (!force) {
        for (const auto& a : images_) {
            if (AttachmentImages::instance().hasFailed(a)) continue;
            if (AttachmentImages::instance().fileFor(a).isEmpty()) return;
        }
    }

    done_ = true;
    deadline_.stop();

    const QString page = DmTranscript::html(header_, entries_, [](const MessageMarkup::Attachment& a) {
        return AttachmentImages::instance().fileFor(a);
    }, names_);

    QSaveFile file(path_);
    const bool ok = file.open(QIODevice::WriteOnly) && file.write(page.toUtf8()) >= 0 && file.commit();
    emit finished(ok, ok ? QString() : file.errorString());
    deleteLater();
}
