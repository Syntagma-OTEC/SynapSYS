#include "UsersItemDelegate.h"
#include "src/utils/AvatarCache.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>

void UsersItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!index.parent().isValid()) {
        QStyleOptionViewItem opt(option);
        opt.font.setBold(true);
        QStyledItemDelegate::paint(painter, opt, index);
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const QRect rect = option.rect;

    // Drawn through the style rather than by hand, so the stylesheet's
    // QTreeView::item rules apply here: same rounded corners, same inset and
    // the same hover colour the channel tree gets, in whichever theme is on.
    QStyleOptionViewItem background(option);
    initStyleOption(&background, index);
    background.text.clear();
    background.icon = QIcon();
    const QWidget* host = option.widget;
    (host ? host->style() : QApplication::style())
        ->drawPrimitive(QStyle::PE_PanelItemViewItem, &background, painter, host);

    const int avatarDiameter = rect.height() - 12;
    const int avatarY = rect.top() + (rect.height() - avatarDiameter) / 2;
    QRect avatarRect(rect.left() + 10, avatarY, avatarDiameter, avatarDiameter);

    QPixmap avatar = avatarFor(index, avatarDiameter, option.palette);
    painter->save();
    QPainterPath clip;
    clip.addEllipse(avatarRect);
    painter->setClipPath(clip);
    painter->drawPixmap(avatarRect, avatar);
    painter->restore();

    const QString username = index.data(UsersTreeModel::UsernameRole).toString();
    const int textX = avatarRect.right() + 10;
    // right(), not width(): the row does not necessarily start at x = 0, and
    // subtracting an absolute x from a width collapses the rectangle when it does not.
    QRect textRect(textX, rect.top() - 2, rect.right() - textX - 24, rect.height());
    // The highest coloured role colours the name, as Discord does.
    const QColor roleColour = index.data(UsersTreeModel::RoleColorRole).value<QColor>();
    painter->setPen(option.state & QStyle::State_Selected
        ? option.palette.highlightedText().color()
        : roleColour.isValid() ? roleColour : option.palette.text().color());
    painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, username);

    const int dotDiameter = 10;
    QRect dotRect(rect.right() - dotDiameter - 8, rect.top() + (rect.height() - dotDiameter) / 2, dotDiameter, dotDiameter);
    painter->setPen(Qt::NoPen);
    painter->setBrush(statusColor(index));
    painter->drawEllipse(dotRect);

    painter->restore();
}

QSize UsersItemDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!index.parent().isValid())
        return QStyledItemDelegate::sizeHint(option, index);
    return QSize(option.rect.width(), 44);
}

QPixmap UsersItemDelegate::avatarFor(const QModelIndex& index, int diameter,
                                     const QPalette& palette) const {
    const QString base64 = index.data(UsersTreeModel::AvatarBase64Role).toString();

    // Keyed on the roster's content hash: cheaper than hashing the base64 per
    // paint, and tied to the picture rather than the person, so a rename strands
    // nothing. Falls back to hashing locally for a row that predates the hash.
    QString key = index.data(UsersTreeModel::AvatarHashRole).toString();
    if (key.isEmpty() && !base64.isEmpty())
        key = QString::fromLatin1(
            QCryptographicHash::hash(base64.toLatin1(), QCryptographicHash::Sha1).toHex());

    const QString cacheKey = key + QLatin1Char('|') + QString::number(diameter);
    if (!key.isEmpty() && avatarCache_.contains(cacheKey))
        return avatarCache_.value(cacheKey);

    QPixmap pix;
    if (!base64.isEmpty()) {
        // Through the one strict decoder, never straight into the codecs.
        const QImage decoded = AvatarCache::decodeUntrusted(QByteArray::fromBase64(base64.toLatin1()));
        if (!decoded.isNull()) pix = QPixmap::fromImage(decoded);
    }

    if (pix.isNull()) {
        // Not cached: a placeholder stored under the real picture's hash would keep
        // the picture from ever appearing once it arrived.
        pix = QPixmap(diameter, diameter);
        pix.fill(Qt::transparent);
        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing);
        QColor placeholder = palette.text().color();
        placeholder.setAlpha(45);
        p.setBrush(placeholder);
        p.setPen(Qt::NoPen);
        p.drawEllipse(0, 0, diameter, diameter);
        return pix;
    }

    pix = pix.scaled(diameter, diameter, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    avatarCache_.insert(cacheKey, pix);
    return pix;
}

QColor UsersItemDelegate::statusColor(const QModelIndex& index) const {
    auto status = static_cast<UsersTreeModel::UserStatus>(index.data(UsersTreeModel::StatusRole).toInt());
    switch (status) {
        case UsersTreeModel::UserStatus::Online:  return QColor("#3ba55d"); // green
        case UsersTreeModel::UserStatus::Offline: return QColor("#5a5e66"); // gray, matches your QSS disabled-text gray
        case UsersTreeModel::UserStatus::Banned:  return QColor("#b01e23"); // red, matches your QSS accent-hover red
    }
    return QColor("#5a5e66");
}
