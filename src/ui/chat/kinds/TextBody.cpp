#include "src/ui/chat/kinds/TextBody.h"

#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/chat/kinds/PostRow.h"

using Attachment = synapsys::utils::MessageMarkup::Attachment;
using FileAttachment = synapsys::utils::MessageMarkup::FileAttachment;

int TextBody::height(const UiMessageDelegate& d, const MessageLayout* layout, const QModelIndex& index) const {
    // A long post shows its start, and "Read all".
    if (PostRow::folded(d, index, layout)) return PostRow::kFold;

    // A message that is only pictures or files has no line of text above them.
    if (index.data(UiMessageModel::BodyRole).toString().trimmed().isEmpty()
        && !index.data(UiMessageModel::DeletedRole).toBool()
        && (!index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>().isEmpty()
            || !index.data(UiMessageModel::FilesRole).value<QVector<FileAttachment>>().isEmpty()))
        return 0;
    return layout ? layout->size.height() : 0;
}

void TextBody::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout* layout) const {
    if (height(d, layout, index) > 0)
        MessageDocument::paint(painter, layout->built, d.contentOrigin(option, index), layout->style,
                               d.revealedSpoilers_.value(index.data(UiMessageModel::MessageIdRole).toString()));
}
