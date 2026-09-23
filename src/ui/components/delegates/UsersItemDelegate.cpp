#include "UsersItemDelegate.h"

#include <QCryptographicHash>
#include <QPainter>
#include <QPainterPath>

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

    if (option.state & QStyle::State_Selected)
        painter->fillRect(rect, option.palette.highlight());
    else if (option.state & QStyle::State_MouseOver)
        painter->fillRect(rect, QColor(36, 40, 48)); // matches qss hover tone

    const int avatarDiameter = rect.height() - 12;
    const int avatarY = rect.top() + (rect.height() - avatarDiameter) / 2;
    QRect avatarRect(rect.left() + 10, avatarY, avatarDiameter, avatarDiameter);

    QPixmap avatar = avatarFor(index, avatarDiameter);
    painter->save();
    QPainterPath clip;
    clip.addEllipse(avatarRect);
    painter->setClipPath(clip);
    painter->drawPixmap(avatarRect, avatar);
    painter->restore();

    const QString username = index.data(UsersTreeModel::UsernameRole).toString();
    const int textX = avatarRect.right() + 10;
    QRect textRect(textX, rect.top() - 2, rect.width() - textX - 24, rect.height());
    painter->setPen(option.state & QStyle::State_Selected
        ? option.palette.highlightedText().color()
        : option.palette.text().color());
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

QPixmap UsersItemDelegate::avatarFor(const QModelIndex& index, int diameter) const {
    const QString base64 = index.data(UsersTreeModel::AvatarBase64Role).toString();

    // The roster's own content hash, which is both cheaper than hashing the
    // base64 on every paint and keyed to the picture rather than the person -
    // so renaming a user no longer strands their old entry in here forever.
    // Falls back to hashing locally for a row that predates the hash.
    QString key = index.data(UsersTreeModel::AvatarHashRole).toString();
    if (key.isEmpty() && !base64.isEmpty())
        key = QString::fromLatin1(
            QCryptographicHash::hash(base64.toLatin1(), QCryptographicHash::Sha1).toHex());

    const QString cacheKey = key + QLatin1Char('|') + QString::number(diameter);
    if (!key.isEmpty() && avatarCache_.contains(cacheKey))
        return avatarCache_.value(cacheKey);

    QPixmap pix;
    if (!base64.isEmpty()) {
        QByteArray bytes = QByteArray::fromBase64(base64.toLatin1());
        pix.loadFromData(bytes);
    }

    if (pix.isNull()) {
        // Deliberately not cached. A user whose avatar is named but not yet
        // fetched would otherwise pin this placeholder under the hash of the
        // real picture, and the picture would never appear once it arrived.
        pix = QPixmap(diameter, diameter);
        pix.fill(Qt::transparent);
        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor(60, 64, 72));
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
        case UsersTreeModel::UserStatus::Offline: return QColor("#5a5e66"); // gray — matches your QSS disabled-text gray
        case UsersTreeModel::UserStatus::Banned:  return QColor("#b01e23"); // red — matches your QSS accent-hover red
    }
    return QColor("#5a5e66");
}
