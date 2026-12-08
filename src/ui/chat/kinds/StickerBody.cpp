#include "src/ui/chat/kinds/StickerBody.h"

#include "src/media/ExpressionCatalog.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>

namespace {
    constexpr int kSize = 160;  // a sticker, the whole of its message
}

int StickerBody::height(const UiMessageDelegate&, const MessageLayout*, const QModelIndex& index) const {
    // As tall as its picture is at the sticker's size.
    const QSize visible = synapsys::utils::ExpressionCatalog::instance().visibleSize(index.data(UiMessageModel::StickerRole).toULongLong());
    return visible.isEmpty() ? kSize : visible.scaled(kSize, kSize, Qt::KeepAspectRatio).height();
}

void StickerBody::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout*) const {
    const quint64 id = index.data(UiMessageModel::StickerRole).toULongLong();
    const QRect box(d.contentOrigin(option, index), QSize(kSize, kSize));
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    auto& catalog = synapsys::utils::ExpressionCatalog::instance();

    // Without the transparent border it may have, so it sits where the message starts.
    const QPixmap pm = catalog.picture(id, kSize, ratio, true);
    if (!pm.isNull()) {
        const QSize shown = (pm.size() / pm.devicePixelRatio()).scaled(box.size(), Qt::KeepAspectRatio);
        painter->drawPixmap(QRect(box.topLeft(), shown), pm);
        return;
    }

    // Not here yet, or gone from the server: its name in its place.
    const auto& colors = synapsys::theme::ThemeColors::instance();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colors.color(QStringLiteral("border")), 1, Qt::DashLine));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);

    const auto m = synapsys::model::expressions::stickerTokenPattern().match(index.data(UiMessageModel::ContentRole).toString());
    const QString name = m.hasMatch() ? m.captured(2) : QString();
    painter->setPen(colors.color(QStringLiteral("text-muted")));
    painter->setFont(option.font);
    painter->drawText(box.adjusted(10, 10, -10, -10), Qt::AlignCenter | Qt::TextWordWrap,
                      catalog.byId(id) ? UiMessageDelegate::tr("label.stickerLoading") : UiMessageDelegate::tr("label.stickerGone").arg(name));
    painter->restore();
}
