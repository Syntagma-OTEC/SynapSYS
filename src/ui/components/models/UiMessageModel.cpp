#include "UiMessageModel.h"

#include "src/utils/AnimatedPicture.h"
#include "src/utils/AppPaths.h"
#include "src/utils/UsernamePolicy.h"
#include "src/utils/CardText.h"
#include "src/utils/MessageMarkup.h"
#include "src/model/User.h"
#include "src/model/Expressions.h"
#include "src/utils/AvatarStore.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/ModerationGlyphs.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QPoint>

#include <algorithm>
#include "src/utils/DateTimeFormat.h"

namespace MessageMarkup = synapsys::utils::MessageMarkup;

namespace {
    /** @brief The largest avatar the server takes, as base64. */
    constexpr qsizetype kMaxAvatarBase64 = (synapsys::utils::AnimatedPicture::kMaxAvatarBytes + 2) / 3 * 4;

    /**
     * @brief Whether an entry may go into the avatar cache.
     *
     * Keyed by a username, which has no tab or line break to split a line
     * of the file with, and holding no more than any avatar can be.
     */
    bool fitsAvatarCache(const QString& username, const QString& base64) {
        return synapsys::utils::isValidUsername(username) && !base64.isEmpty() && base64.size() <= kMaxAvatarBase64
            && !base64.contains(QLatin1Char('\t')) && !base64.contains(QLatin1Char('\n')) && !base64.contains(QLatin1Char('\r'));
    }
}

UiMessageModel::UiMessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
    // A new format, or midnight turning "Today" into "Yesterday", rewrites
    // every timestamp and separator.
    connect(&DateTimeFormat::instance(), &DateTimeFormat::changed, this, [this] {
        if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {TimestampRole, DaySeparatorRole, ShortTimeRole});
    });

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    connect(m_saveTimer, &QTimer::timeout, this, &UiMessageModel::saveProfilePictureCache);
}

UiMessageModel::~UiMessageModel() {
    if (m_saveTimer && m_saveTimer->isActive()) {
        m_saveTimer->stop();
        saveProfilePictureCache();
    }
}

int UiMessageModel::rowCount(const QModelIndex &parent) const {
    Q_UNUSED(parent);
    return m_messages.size();
}

QMap<QString, QString> UiMessageModel::profilePictureCacheMap() const {
    QMap<QString, QString> result;
    for (auto it = profilePictureCache.constBegin(); it != profilePictureCache.constEnd(); ++it)
        result.insert(it.key(), it.value());
    return result;
}

void UiMessageModel::refreshProfilePictures() {
    emit dataChanged(index(0), index(rowCount() - 1), {ProfilePictureRole});
}

bool UiMessageModel::isReflexPost(const Message& msg) {
    return msg.userId() == Message::kReflexAuthorId && !msg.reflexId().isEmpty();
}

const QString& UiMessageModel::reflexAvatar() {
    // A lightning bolt on the accent: a reflex's mark wherever it has no picture of its own.
    static const QString avatar = [] {
        constexpr int edge = 128;
        QImage image(edge, edge, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);

        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing, true);
        const auto& theme = synapsys::theme::ThemeColors::instance();
        p.setPen(Qt::NoPen);
        p.setBrush(theme.color(QStringLiteral("accent")));
        p.drawEllipse(QRectF(0, 0, edge, edge));

        QPainterPath bolt;
        const qreal u = edge / 24.0;
        bolt.moveTo(13 * u, 4 * u);
        bolt.lineTo(6 * u, 13.5 * u);
        bolt.lineTo(11.2 * u, 13.5 * u);
        bolt.lineTo(10.2 * u, 20 * u);
        bolt.lineTo(17.5 * u, 10.5 * u);
        bolt.lineTo(12.2 * u, 10.5 * u);
        bolt.closeSubpath();
        p.fillPath(bolt, theme.color(QStringLiteral("selected-text")));
        p.end();

        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return QString::fromLatin1(png.toBase64());
    }();
    return avatar;
}

void UiMessageModel::askForReflexPictures(const QList<Message>& messages) {
    QStringList wanted;
    for (const Message& m : messages) {
        const QString hash = m.personaPicture();
        if (!isReflexPost(m) || hash.isEmpty() || askedPictures_.contains(hash)) continue;
        askedPictures_.insert(hash);
        if (synapsys::utils::AvatarStore::instance().get(hash).isEmpty()) wanted << hash;
    }
    if (!wanted.isEmpty()) emit picturesNeeded(wanted);
}

bool UiMessageModel::isFromDeletedAccount(const Message& msg) const {
    if (msg.userId() == static_cast<quint64>(synapsys::model::User::kDeletedUserId)) return true;
    // A reflex has no account, and never had one.
    if (msg.userId() == Message::kReflexAuthorId) return false;
    if (msg.userId() == 0) return false;
    if (rosterKnown_) return !currentNameByUserId_.contains(msg.userId());
    // Before the member list: the server names every author it still has.
    return msg.username().isEmpty();
}

const QString& UiMessageModel::deletedAccountAvatar() {
    static const QString avatar = [] {
        QFile f(QStringLiteral(":/style/assets/user.png"));
        return f.open(QIODevice::ReadOnly) ? QString::fromLatin1(f.readAll().toBase64()) : QString();
    }();
    return avatar;
}

QString UiMessageModel::usernameFor(const Message& msg) const {
    // A reflex goes by the name it posts under, which can never pass for a member's.
    if (isReflexPost(msg)) return msg.personaName().isEmpty() ? tr("label.unnamedReflex") : msg.personaName();
    if (msg.userId() == Message::kReflexAuthorId) return tr("label.unnamedReflex");
    if (isFromDeletedAccount(msg)) return tr("label.deletedUser");
    // Fall back to the stored name for anything predating user ids, and for
    // system messages that have no author.
    if (msg.userId() == 0) return msg.username();
    return currentNameByUserId_.value(msg.userId(), msg.username());
}

QString UiMessageModel::shownNameFor(const Message& msg) const {
    if (isFromDeletedAccount(msg) || msg.userId() == 0 || msg.userId() == Message::kReflexAuthorId) return usernameFor(msg);
    return displayNameByUserId_.value(msg.userId(), usernameFor(msg));
}

void UiMessageModel::setUserNames(const QHash<quint64, QString>& namesByUserId, const QHash<quint64, QString>& displayNamesByUserId) {
    // The member list is every account there is, so it replaces what was
    // known: an id that has left it belongs to a deleted account.
    QHash<quint64, QString> names;
    for (auto it = namesByUserId.constBegin(); it != namesByUserId.constEnd(); ++it)
        if (it.key() != 0 && !it.value().isEmpty()) names.insert(it.key(), it.value());

    // Only for accounts there are.
    QHash<quint64, QString> shown;
    for (auto it = displayNamesByUserId.constBegin(); it != displayNamesByUserId.constEnd(); ++it)
        if (names.contains(it.key()) && !it.value().isEmpty()) shown.insert(it.key(), it.value());

    const bool changed = !rosterKnown_ || names != currentNameByUserId_ || shown != displayNameByUserId_;
    currentNameByUserId_ = names;
    displayNameByUserId_ = shown;
    rosterKnown_ = true;
    if (changed) emit contextChanged();

    if (!changed || rowCount() == 0) return;

    // Mentions and reply previews name people too, so they are redone with the rest.
    markupCache_.clear();
    emit dataChanged(index(0), index(rowCount() - 1),
                     {UsernameRole, ShownNameRole, ProfilePictureRole, BodyRole, ReplyPreviewRole});
}

void UiMessageModel::setUserRoles(const QHash<quint64, QVector<quint64>>& rolesByUserId) {
    if (rolesByUserId_ == rolesByUserId) return;
    rolesByUserId_ = rolesByUserId;
    if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {AuthorColorRole});
    emit contextChanged();
}

void UiMessageModel::setRoles(const QVector<synapsys::model::RoleDef>& roles) {
    roles_ = roles;
    if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {AuthorColorRole});
    emit contextChanged();
}

QColor UiMessageModel::authorColor(quint64 userId) const {
    if (userId == 0 || roles_.isEmpty()) return {};

    // The highest role with a colour colours the name.
    const QVector<quint64> held = rolesByUserId_.value(userId);
    const bool owner = held.contains(synapsys::model::kOwnerRoleId);
    int bestPosition = -1;
    QColor best;

    for (const synapsys::model::RoleDef& r : roles_) {
        if (r.color == 0) continue;
        if (!(held.contains(r.id) || (owner && r.isOwner()))) continue;
        if (r.position > bestPosition) { bestPosition = r.position; best = QColor::fromRgb(r.color); }
    }
    return best;
}

void UiMessageModel::setOwnUserId(quint64 userId) {
    if (ownUserId_ == userId) return;
    ownUserId_ = userId;
    markupCache_.clear();
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {MentionsMeRole});
    emit contextChanged();
}

void UiMessageModel::setOwnRoles(const QVector<quint64>& roles) {
    if (ownRoles_ == roles) return;
    ownRoles_ = roles;
    markupCache_.clear();
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {MentionsMeRole});
    emit contextChanged();
}

void UiMessageModel::followContextOf(UiMessageModel* source) {
    if (!source || source == this) return;
    savesAvatars_ = false;

    auto take = [this, source] {
        // The source's pictures and no others: what another server's names had goes with it.
        for (auto it = profilePictureCache.begin(); it != profilePictureCache.end();)
            it = source->profilePictureCache.contains(it.key()) ? std::next(it) : profilePictureCache.erase(it);

        QMap<QString, QString> avatars;
        for (auto it = source->profilePictureCache.constBegin(); it != source->profilePictureCache.constEnd(); ++it)
            avatars.insert(it.key(), it.value());
        setProfilePictureCache(avatars);
        if (source->rosterKnown_) setUserNames(source->currentNameByUserId_, source->displayNameByUserId_);
        setUserRoles(source->rolesByUserId_);
        setRoles(source->roles_);
        setChannelNames(source->channelNames_);
        setOwnUserId(source->ownUserId_);
        setOwnRoles(source->ownRoles_);
    };

    take();
    connect(source, &UiMessageModel::contextChanged, this, take);
}

QString UiMessageModel::nameForUserId(quint64 userId) const {
    const QString name = displayNameByUserId_.value(userId, currentNameByUserId_.value(userId));
    if (!name.isEmpty()) return name;

    const bool deleted = userId == static_cast<quint64>(synapsys::model::User::kDeletedUserId) || rosterKnown_;
    return deleted ? tr("label.deletedUser") : tr("label.unknownUser");
}

QString UiMessageModel::nameForChannelId(quint64 channelId) const {
    const QString name = channelNames_.value(QString::number(channelId));
    return name.isEmpty() ? tr("label.unknownChannel") : name;
}

QString UiMessageModel::nameForRoleId(quint64 roleId) const {
    for (const synapsys::model::RoleDef& r : roles_)
        if (r.id == roleId) return r.name;
    return tr("label.deletedRole");
}

QColor UiMessageModel::colorForRoleId(quint64 roleId) const {
    for (const synapsys::model::RoleDef& r : roles_)
        if (r.id == roleId) return r.color ? QColor::fromRgb(r.color) : QColor();
    return {};
}

QVector<QPair<QString, quint64>> UiMessageModel::channelList() const {
    QVector<QPair<QString, quint64>> out;
    for (auto it = channelNames_.constBegin(); it != channelNames_.constEnd(); ++it)
        out.append({ it.value(), it.key().toULongLong() });
    return out;
}

const UiMessageModel::Markup& UiMessageModel::markupFor(const Message& msg) const {
    const QString key = msg.id() + QChar(0) + msg.content();
    auto it = markupCache_.constFind(key);
    if (it != markupCache_.constEnd()) return *it;

    Markup m;
    // A card's content is its words, not text: no body, no files, no reply.
    if (synapsys::model::cards::isCardKind(msg.kind())) return *markupCache_.insert(key, m);

    // A post's text is its body; its one picture is its cover, drawn with the title.
    if (msg.kind() == synapsys::model::posts::kPost) {
        const QString body = synapsys::utils::cards::postOf(msg).body;
        m.body = MessageMarkup::body(body);
        const auto pictures = MessageMarkup::attachments(body);
        if (!pictures.isEmpty()) m.previewImage = pictures.first();
        m.mentionsMe = ownUserId_ != 0 && MessageMarkup::mentionedUsers(m.body).contains(ownUserId_);
        return *markupCache_.insert(key, m);
    }

    // A forum post's body is a message's markup: pictures, files and all, under its title.
    // A media item's is what it shows, under its title, which stands for its words.
    const bool item = msg.kind() == synapsys::model::media::kMedia;
    const QString source = msg.kind() == synapsys::model::forum::kForum ? synapsys::utils::cards::postOf(msg).body
                         : item ? synapsys::utils::cards::mediaOf(msg).body : msg.content();

    m.replyRef = MessageMarkup::replyRef(source);
    m.mentionsMe = ownUserId_ != 0 && MessageMarkup::replyPing(source) == ownUserId_;
    m.body = item ? synapsys::utils::cards::mediaOf(msg).title : MessageMarkup::body(source);
    m.attachments = MessageMarkup::attachments(source);

    // A card for a link the message does not show is not shown either. A
    // media item's card is the item itself, with no words around it.
    m.preview = MessageMarkup::linkPreview(source);
    if (!item && m.preview.isValid() && !MessageMarkup::previewFitsBody(m.preview, m.body)) m.preview = {};

    // The preview's picture is drawn in its card, not among the images.
    if (m.preview.isValid() && !m.preview.imageId.isEmpty()) {
        for (int i = 0; i < m.attachments.size(); ++i) {
            if (m.attachments[i].id != m.preview.imageId) continue;
            m.previewImage = m.attachments.takeAt(i);
            break;
        }
    }

    // A video's poster likewise, in the video's card.
    m.files = MessageMarkup::files(source);
    for (const MessageMarkup::FileAttachment& f : m.files) {
        MessageMarkup::Attachment poster;
        for (int i = 0; !f.posterId.isEmpty() && i < m.attachments.size(); ++i) {
            if (m.attachments[i].id != f.posterId) continue;
            poster = m.attachments.takeAt(i);
            break;
        }
        m.posters.append(poster);
    }

    if (ownUserId_ != 0) {
        // The server stamped whether the author could ping everyone; from
        // anyone who could not, @everyone and @here are plain words.
        const bool broadcasts = msg.mentionEveryone();
        m.mentionsMe = m.mentionsMe
            || MessageMarkup::mentionedUsers(m.body).contains(ownUserId_)
            || (broadcasts && (MessageMarkup::mentionsEveryone(m.body) || MessageMarkup::mentionsHere(m.body)));

        // A role of ours counts only where the server let the author ping it.
        if (!m.mentionsMe) {
            const QVector<quint64> stamped = msg.mentionRoles();
            for (quint64 role : MessageMarkup::mentionedRoles(m.body))
                if (stamped.contains(role) && ownRoles_.contains(role)) { m.mentionsMe = true; break; }
        }
    }

    return *markupCache_.insert(key, m);
}

void UiMessageModel::setChannelNames(const QHash<QString, QString>& namesById) {
    if (channelNames_ == namesById) return;
    channelNames_ = namesById;
    notifyReplyPreviewsChanged();
    emit contextChanged();
}

QVariantMap UiMessageModel::replyPreviewFor(const QString& ref, const QString& replyChannelId) const {
    QVariantMap preview;

    const Message* parent = nullptr;
    const int row = rowForMessageId(ref);
    if (row >= 0) parent = &m_messages[row];
    else if (auto it = referenced_.constFind(ref); it != referenced_.constEnd()) parent = &it.value();

    if (!parent) {
        const bool gone = repliesResolveLocally_ || missingRefs_.contains(ref);
        preview["state"] = gone ? QStringLiteral("deleted") : QStringLiteral("pending");
        return preview;
    }
    if (parent->deleted()) {
        preview["state"] = QStringLiteral("deleted");
        return preview;
    }

    const QString author = shownNameFor(*parent);
    preview["state"]   = QStringLiteral("ready");
    preview["author"]  = author;
    preview["excerpt"] = MessageDocument::plainExcerpt(synapsys::utils::cards::summary(*parent),
                                                [this](quint64 id) { return nameForUserId(id); }, 120,
                                                [this](quint64 id) { return nameForChannelId(id); },
                                                [this](quint64 id) { return nameForRoleId(id); });
    preview["avatar"]  = isFromDeletedAccount(*parent) ? deletedAccountAvatar() : profilePictureCache.value(usernameFor(*parent));

    // Moved apart, by a bulk move of either one: say where the parent is now.
    if (!parent->channelId().isEmpty() && !replyChannelId.isEmpty() && parent->channelId() != replyChannelId) {
        const QString name = channelNames_.value(parent->channelId());
        preview["channel"] = name.isEmpty() ? tr("label.unknownChannel") : name;
    }

    return preview;
}

void UiMessageModel::notifyReplyPreviewsChanged() {
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {ReplyPreviewRole});
}

void UiMessageModel::setRepliesResolveLocally(bool local) {
    if (repliesResolveLocally_ == local) return;
    repliesResolveLocally_ = local;
    notifyReplyPreviewsChanged();
}

void UiMessageModel::addReferencedMessages(const QList<Message>& messages) {
    if (messages.isEmpty()) return;

    for (const Message& m : messages) {
        if (m.id().isEmpty()) continue;
        referenced_.insert(m.id(), m);
        missingRefs_.remove(m.id());
    }

    notifyReplyPreviewsChanged();
}

QString UiMessageModel::referencedChannelId(const QString& messageId) const {
    auto it = referenced_.constFind(messageId);
    return it == referenced_.constEnd() ? QString() : it->channelId();
}

void UiMessageModel::markReferencesMissing(const QStringList& ids) {
    if (ids.isEmpty()) return;
    for (const QString& id : ids) missingRefs_.insert(id);
    notifyReplyPreviewsChanged();
}

QStringList UiMessageModel::unresolvedReplyRefs() const {
    QSet<QString> wanted;
    for (const Message& msg : m_messages) {
        const QString ref = markupFor(msg).replyRef;
        if (ref.isEmpty() || wanted.contains(ref)) continue;
        if (rowForMessageId(ref) >= 0 || referenced_.contains(ref) || missingRefs_.contains(ref)) continue;
        wanted.insert(ref);
    }
    return wanted.values();
}

int UiMessageModel::rowForMessageId(const QString& messageId) const {
    if (messageId.isEmpty()) return -1;

    if (rowIndexDirty_) {
        rowById_.clear();
        for (int i = 0; i < m_messages.size(); ++i)
            if (!m_messages[i].id().isEmpty()) rowById_.insert(m_messages[i].id(), i);
        rowIndexDirty_ = false;
    }

    return rowById_.value(messageId, -1);
}

QString UiMessageModel::newestMessageId() const {
    for (int i = m_messages.size() - 1; i >= 0; --i) {
        const QString id = m_messages[i].id();
        // Not a divider, and not an answer only this user sees: neither is a message the server knows.
        if (!id.isEmpty() && !id.startsWith(QStringLiteral("divider-")) && !id.startsWith(QStringLiteral("local-"))) return id;
    }
    return {};
}

void UiMessageModel::setProfilePictureCache(const QMap<QString, QString>& cache) {
    bool changed = false;
    for (auto it = cache.constBegin(); it != cache.constEnd(); ++it) {
        if (!fitsAvatarCache(it.key(), it.value())) continue;

        auto existing = profilePictureCache.constFind(it.key());
        if (existing == profilePictureCache.constEnd() && profilePictureCache.size() >= kMaxCachedAvatars) continue;
        if (existing == profilePictureCache.constEnd() || existing.value() != it.value()) {
            profilePictureCache[it.key()] = it.value();
            changed = true;
        }
    }

    if (!changed) return; // avoid a disk write + full-model dataChanged for a no-op update

    if (savesAvatars_) scheduleProfilePictureCacheSave();
    emit dataChanged(index(0), index(rowCount() - 1), {ProfilePictureRole});
    emit contextChanged();
}

QVariant UiMessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_messages.size()) {
        return QVariant();
    }

    const Message &msg = m_messages[index.row()];
    switch(role) {
    case UsernameRole: return usernameFor(msg);
    case ShownNameRole: return shownNameFor(msg);
    case ReflexRole: return isReflexPost(msg) ? msg.reflexId() : QString();
    case PrivateRole: return isPrivateAnswer(msg);

    case InvocationRole: {
        // Who used it, by the name they are shown by now; what they asked, as the server wrote it.
        if (!isReflexPost(msg) || msg.invokerId() == 0) return QVariant();
        const quint64 who = msg.invokerId();
        const QString name = displayNameByUserId_.value(who, currentNameByUserId_.value(who));
        return QVariantMap{ {"name", name.isEmpty() ? tr("label.deletedUser") : name}, {"used", msg.invocationName()},
                            {"kind", msg.invocationKind()}, {"args", msg.invocationArgs()} };
    }

    case ContentRole:
        // A channel's notice has no text of its own: it says who did what.
        if (msg.kind() == QLatin1String("pin") && msg.content().isEmpty())
            return tr("label.pinNotice").arg(shownNameFor(msg));
        // A card as what it asks: what is copied, quoted and searched for.
        return synapsys::utils::cards::summary(msg);

    case PostTitleRole:
        // Invalid for anything that is not a post, so a post with no title is still one: an announcement's, or a forum's.
        if ((msg.kind() != synapsys::model::posts::kPost && msg.kind() != synapsys::model::forum::kForum) || msg.deleted())
            return QVariant();
        return synapsys::utils::cards::postOf(msg).title;

    case ForumStateRole:
        if (msg.kind() != synapsys::model::forum::kForum || msg.deleted()) return QVariant();
        return QVariant::fromValue(msg.card());

    case PostCoverRole: {
        if (msg.kind() != synapsys::model::posts::kPost || msg.deleted()) return QVariant();
        const auto& cover = markupFor(msg).previewImage;
        return cover.id.isEmpty() ? QVariant() : QVariant::fromValue(cover);
    }

    case PostLayoutRole:
        if (msg.kind() != synapsys::model::posts::kPost || msg.deleted()) return QVariant();
        return static_cast<int>(synapsys::utils::cards::postOf(msg).layout);

    case CardRole: {
        if (!synapsys::model::cards::isCardKind(msg.kind()) || msg.deleted()) return QVariant();
        return QVariant::fromValue(QJsonObject{ {"kind", msg.kind()}, {"words", synapsys::utils::cards::wordsOf(msg)},
                                                {"state", msg.card()} });
    }

    case ReflexCardRole:
        if (msg.kind() != QLatin1String("rcard") || msg.deleted() || msg.card().isEmpty()) return QVariant();
        return QVariant::fromValue(msg.card());

    case DividerRole: return isDivider(msg);
    case PinnedRole: return msg.pinned();
    case ReactionsRole: return QVariant::fromValue(msg.reactions());
    case ThreadIdRole: return msg.threadId();

    case StickerRole: {
        const auto m = synapsys::model::expressions::stickerTokenPattern().match(synapsys::utils::MessageMarkup::body(msg.content()));
        return m.hasMatch() ? m.captured(1).toULongLong() : 0ull;
    }

    case NoticeTargetRole: return msg.kind() == QLatin1String("pin") ? msg.target() : QString();
    case TimestampRole: return DateTimeFormat::instance().messageTimestamp(msg.timestamp().toLocalTime());
    case ShortTimeRole: return DateTimeFormat::instance().formatTime(msg.timestamp().toLocalTime().time());
    case ContinuationRole: return continuesPrevious(index.row());
    case NewMessagesRole: return !newMessagesId_.isEmpty() && msg.id() == newMessagesId_;

    case DaySeparatorRole: {
        // Above the first message of each day, dividers aside.
        if (isDivider(msg)) return QString();
        const QDate day = msg.timestamp().toLocalTime().date();
        for (int i = index.row() - 1; i >= 0; --i) {
            if (isDivider(m_messages[i])) continue;
            if (m_messages[i].timestamp().toLocalTime().date() == day) return QString();
            break;
        }
        return DateTimeFormat::instance().daySeparator(day);
    }

    case ProfilePictureRole:
        if (msg.userId() == Message::kReflexAuthorId) {
            const QString own = msg.personaPicture().isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(msg.personaPicture());
            return own.isEmpty() ? reflexAvatar() : own;
        }
        return isFromDeletedAccount(msg) ? deletedAccountAvatar() : profilePictureCache.value(usernameFor(msg), QString());

    case MessageIdRole:  return msg.id();
    case EditedRole:     return msg.edited();
    case DeletedRole:    return msg.deleted();
    case AuthorRoleRole: return msg.authorRole();
    case MentionEveryoneRole: return msg.mentionEveryone();
    case MentionRolesRole: return QVariant::fromValue(msg.mentionRoles());
    case AuthorColorRole: return msg.userId() == Message::kReflexAuthorId ? QVariant() : authorColor(msg.userId());
    case UserIdRole:     return QVariant::fromValue<quint64>(msg.userId());
    case BodyRole:           return markupFor(msg).body;
    case MentionsMeRole:     return markupFor(msg).mentionsMe;
    case ReplyRefRole:       return markupFor(msg).replyRef;
    case AttachmentsRole:    return QVariant::fromValue(markupFor(msg).attachments);
    case FilesRole:          return QVariant::fromValue(markupFor(msg).files);
    case PostersRole:        return QVariant::fromValue(markupFor(msg).posters);

    case LinkPreviewRole: {
        const MessageMarkup::LinkPreview& p = markupFor(msg).preview;
        if (!p.isValid()) return QVariantMap();
        return QVariantMap{ {"url", p.url}, {"site", MessageMarkup::previewSiteLine(p)}, {"title", p.title}, {"description", p.description} };
    }

    case LinkPreviewImageRole: {
        if (msg.kind() == synapsys::model::posts::kPost) return QVariant();
        const auto& image = markupFor(msg).previewImage;
        return image.id.isEmpty() ? QVariant() : QVariant::fromValue(image);
    }

    case ReplyPreviewRole: {
        const QString ref = markupFor(msg).replyRef;
        return ref.isEmpty() ? QVariant() : QVariant(replyPreviewFor(ref, msg.channelId()));
    }

    default: return QVariant();
    }
}

bool UiMessageModel::continuesPrevious(int row) const {
    if (row <= 0 || row >= m_messages.size()) return false;
    const Message& msg = m_messages[row];
    const Message& above = m_messages[row - 1];

    if (isDivider(msg) || isDivider(above)) return false;
    // A post stands on its own, and so does what follows one.
    if (msg.kind() == synapsys::model::posts::kPost || above.kind() == synapsys::model::posts::kPost
        || msg.kind() == synapsys::model::forum::kForum || above.kind() == synapsys::model::forum::kForum) return false;
    // A pinned one always shows its name, and that it is pinned beside it.
    if (msg.pinned()) return false;
    // The line between them starts it again.
    if (!newMessagesId_.isEmpty() && msg.id() == newMessagesId_) return false;
    if (msg.userId() != above.userId() || usernameFor(msg) != usernameFor(above)) return false;
    if (msg.reflexId() != above.reflexId()) return false;
    // An answer says who asked above it; one only this user sees stands in a box of its own.
    if (msg.invokerId() != 0 || isPrivateAnswer(msg) || isPrivateAnswer(above)) return false;
    if (!markupFor(msg).replyRef.isEmpty()) return false;

    const qint64 gap = above.timestamp().secsTo(msg.timestamp());
    if (gap < 0 || gap > kContinuationSeconds) return false;
    return above.timestamp().toLocalTime().date() == msg.timestamp().toLocalTime().date();
}

void UiMessageModel::addMessage(const Message &msg) {
    if (msg.deleted()) return;

    askForReflexPictures({ msg });
    beginInsertRows(QModelIndex(), m_messages.size(), m_messages.size());
    m_messages.append(msg);
    rowIndexDirty_ = true;
    endInsertRows();
}

void UiMessageModel::setMessages(const QList<Message> &messages) {
    askForReflexPictures(messages);
    beginResetModel();
    m_messages.clear();
    for (const Message& m : messages)
        if (!m.deleted()) m_messages.append(m);
    rowIndexDirty_ = true;
    markupCache_.clear();
    endResetModel();
}

void UiMessageModel::clear() {
    beginResetModel();
    m_messages.clear();
    rowIndexDirty_ = true;
    markupCache_.clear();
    referenced_.clear();
    missingRefs_.clear();

    const bool hadLine = hasNewMessages();
    newMessagesId_.clear();
    newMessagesAbove_ = false;
    endResetModel();

    if (hadLine) emit newMessagesLineChanged();
}

QString UiMessageModel::profilePictureCachePath(const QString& serverTag) {
    static const QRegularExpression tagShape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    if (!tagShape.match(serverTag).hasMatch()) return {};

    // Under the app's own data, not wherever the process happened to start.
    return synapsys::utils::appDataDir() + QStringLiteral("/profilePictures/") + serverTag + QStringLiteral(".cch");
}

void UiMessageModel::setAvatarScope(const QString& serverTag) {
    if (serverTag == avatarScope_) return;

    // What the old one learned is written out under its own name first.
    if (m_saveTimer->isActive()) {
        m_saveTimer->stop();
        saveProfilePictureCache();
    }

    // Unscoped is this login before its server was known: what it learned
    // is the new server's. Anything else is another server's, and goes.
    const QHash<QString, QString> carried = avatarScope_.isEmpty() ? profilePictureCache : QHash<QString, QString>();
    avatarScope_ = serverTag;
    profilePictureCache.clear();
    loadProfilePictureCache();

    for (auto it = carried.constBegin(); it != carried.constEnd(); ++it)
        if (profilePictureCache.size() < kMaxCachedAvatars || profilePictureCache.contains(it.key()))
            profilePictureCache.insert(it.key(), it.value());

    if (!carried.isEmpty() && savesAvatars_) scheduleProfilePictureCacheSave();
    if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {ProfilePictureRole});
    emit contextChanged();
}

void UiMessageModel::loadProfilePictureCache() {
    // The one file every server once shared goes: its names were not told apart by server.
    QFile::remove(synapsys::utils::appDataDir() + QStringLiteral("/profilePictureCache.cch"));

    const QString path = profilePictureCachePath(avatarScope_);
    if (path.isEmpty()) return;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return; // none yet

    // Held to the same rules as what comes in, in case the file was not written by this client.
    QTextStream in(&file);
    while (!in.atEnd() && profilePictureCache.size() < kMaxCachedAvatars) {
        const QString line = in.readLine(kMaxAvatarBase64 + 64);
        const qsizetype sep = line.indexOf(QLatin1Char('\t'));
        if (sep < 1) continue;

        const QString key = line.left(sep);
        const QString value = line.mid(sep + 1);
        if (fitsAvatarCache(key, value)) profilePictureCache.insert(key, value);
    }
}

void UiMessageModel::saveProfilePictureCache() {
    const QString path = profilePictureCachePath(avatarScope_);
    if (path.isEmpty()) return;
    synapsys::utils::makePrivateDir(QFileInfo(path).absolutePath());

    // Written whole or not at all: a write cut short leaves the last good file.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return;

    QTextStream out(&file);
    for (auto it = profilePictureCache.constBegin(); it != profilePictureCache.constEnd(); ++it)
        if (fitsAvatarCache(it.key(), it.value())) out << it.key() << "\t" << it.value() << "\n";
    out.flush();

    if (file.commit()) synapsys::utils::makePrivateFile(path);
}

void UiMessageModel::prependMessages(const QList<Message>& all) {
    QList<Message> messages;
    for (const Message& m : all)
        if (!m.deleted()) messages.append(m);
    if (messages.isEmpty()) return;
    askForReflexPictures(messages);

    beginInsertRows(QModelIndex(), 0, messages.size() - 1);
    m_messages = messages + m_messages;
    rowIndexDirty_ = true;
    endInsertRows();

    // The message that used to open the list may share its day with the page
    // above it now, and lose its separator, or follow on from its last message.
    const QModelIndex formerFirst = index(static_cast<int>(messages.size()));
    emit dataChanged(formerFirst, formerFirst, {DaySeparatorRole, ContinuationRole});

    // An older page can hold the parent of a reply already on screen.
    notifyReplyPreviewsChanged();
}

void UiMessageModel::editMessage(const QString& messageId, const QString& newContent) {
    for (int i = 0; i < m_messages.size(); ++i) {
        if (m_messages[i].id() == messageId) {
            m_messages[i].setContent(newContent);
            m_messages[i].setEdited(true);
            m_messages[i].setEditedAt(QDateTime::currentDateTime());
            QModelIndex idx = index(i);
            emit dataChanged(idx, idx, {ContentRole, EditedRole, BodyRole, AttachmentsRole, FilesRole, PostersRole,
                                        MentionsMeRole, ReplyRefRole, ReplyPreviewRole});
            notifyReplyPreviewsChanged();
            return;
        }
    }

    if (auto it = referenced_.find(messageId); it != referenced_.end()) {
        it->setContent(newContent);
        it->setEdited(true);
        notifyReplyPreviewsChanged();
    }
}

void UiMessageModel::deleteMessage(const QString& messageId) {
    const int row = rowForMessageId(messageId);
    // The line goes down to the message after it, if there is one.
    if (row >= 0 && messageId == newMessagesId_) {
        newMessagesId_ = row + 1 < m_messages.size() ? m_messages[row + 1].id() : QString();
        emit newMessagesLineChanged();
    }

    if (row >= 0) {
        beginRemoveRows(QModelIndex(), row, row);
        m_messages.removeAt(row);
        rowIndexDirty_ = true;
        endRemoveRows();

        // The one below may have shared its day with it, and gains a separator;
        // or followed on from it, and now starts with its name again.
        if (row < m_messages.size()) {
            const QModelIndex below = index(row);
            emit dataChanged(below, below, {DaySeparatorRole, ContinuationRole, NewMessagesRole});
        }
    }

    // A reply to it now says its original was deleted.
    referenced_.remove(messageId);
    missingRefs_.insert(messageId);
    notifyReplyPreviewsChanged();
}

QString UiMessageModel::oldestMessageId() const {
    for (const Message& m : m_messages)
        if (!m.id().startsWith(QStringLiteral("divider-")) && !m.id().startsWith(QStringLiteral("local-"))) return m.id();
    return {};
}

void UiMessageModel::appendMessages(const QList<Message>& messages) {
    QList<Message> fresh;
    for (const Message& m : messages)
        if (!m.deleted() && rowForMessageId(m.id()) < 0) fresh.append(m);
    if (fresh.isEmpty()) return;
    askForReflexPictures(fresh);

    beginInsertRows(QModelIndex(), m_messages.size(), m_messages.size() + fresh.size() - 1);
    m_messages.append(fresh);
    rowIndexDirty_ = true;
    endInsertRows();
}

void UiMessageModel::setNewMessagesLine(const QString& messageId) {
    if (messageId == newMessagesId_ && !newMessagesAbove_) return;

    const QString before = newMessagesId_;
    newMessagesId_ = messageId;
    newMessagesAbove_ = false;

    notifyNewMessagesRow(before);
    notifyNewMessagesRow(newMessagesId_);
    emit newMessagesLineChanged();
}

void UiMessageModel::setNewMessagesAbove(bool above) {
    if (above == newMessagesAbove_ && (!above || newMessagesId_.isEmpty())) return;

    const QString before = newMessagesId_;
    newMessagesId_.clear();
    newMessagesAbove_ = above;

    notifyNewMessagesRow(before);
    emit newMessagesLineChanged();
}

void UiMessageModel::setPinned(const QString& messageId, const QDateTime& at, quint64 by) {
    const int row = rowForMessageId(messageId);
    if (row < 0) return;

    m_messages[row].setPinned(at, by);
    const QModelIndex at_ = index(row);
    emit dataChanged(at_, at_, {PinnedRole, ContinuationRole});
}

void UiMessageModel::setThreadOf(const QString& messageId, const QString& threadId) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || m_messages[row].threadId() == threadId) return;

    m_messages[row].setThreadId(threadId);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ThreadIdRole});
}

void UiMessageModel::refreshThreadChips() {
    for (int row = 0; row < m_messages.size(); ++row)
        if (!m_messages[row].threadId().isEmpty()) emit dataChanged(index(row), index(row), {ThreadChipRole});
}

bool UiMessageModel::setReaction(const QString& messageId, const QString& key, quint64 userId, bool on) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || !m_messages[row].setReaction(key, userId, on)) return false;

    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ReactionsRole});
    return true;
}

bool UiMessageModel::clearReaction(const QString& messageId, const QString& key) {
    const int row = rowForMessageId(messageId);
    if (row < 0) return false;

    QVector<synapsys::model::Reaction> reactions = m_messages[row].reactions();
    const auto gone = std::remove_if(reactions.begin(), reactions.end(), [&key](const auto& r) { return r.key == key; });
    if (gone == reactions.end()) return false;
    reactions.erase(gone, reactions.end());
    m_messages[row].setReactions(reactions);

    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ReactionsRole});
    return true;
}

bool UiMessageModel::setCard(const QString& messageId, const QJsonObject& state) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || !synapsys::model::cards::isCardKind(m_messages[row].kind()) || state.isEmpty()) return false;

    QJsonObject next = state;
    const QJsonObject& was = m_messages[row].card();
    for (const char* own : { "mine", "answered" })
        if (!next.contains(QLatin1String(own)) && was.contains(QLatin1String(own))) next[QLatin1String(own)] = was[QLatin1String(own)];
    if (next == was) return true;

    m_messages[row].setCard(next);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {CardRole});
    return true;
}

bool UiMessageModel::setReflexDecided(const QString& messageId, const QJsonObject& decided) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || m_messages[row].kind() != QLatin1String("rcard") || decided.isEmpty()) return false;
    QJsonObject card = m_messages[row].card();
    if (card.value("decided").toObject() == decided) return true;

    card["decided"] = decided;
    m_messages[row].setCard(card);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ReflexCardRole});
    return true;
}

bool UiMessageModel::setForumState(const QString& messageId, const QJsonObject& state) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || m_messages[row].kind() != synapsys::model::forum::kForum || state.isEmpty()) return false;
    if (m_messages[row].card() == state) return true;

    m_messages[row].setCard(state);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ForumStateRole});
    return true;
}

void UiMessageModel::clearNewMessagesLine() {
    if (!hasNewMessages()) return;

    const QString before = newMessagesId_;
    newMessagesId_.clear();
    newMessagesAbove_ = false;

    notifyNewMessagesRow(before);
    emit newMessagesLineChanged();
}

void UiMessageModel::notifyNewMessagesRow(const QString& messageId) {
    const int row = rowForMessageId(messageId);
    if (row < 0) return;

    const QModelIndex at = index(row);
    emit dataChanged(at, at, {NewMessagesRole, ContinuationRole});
}

void UiMessageModel::scheduleProfilePictureCacheSave() {
    m_saveTimer->start(1000); // restarts the countdown on every call, write happens ~1s after the last update in a burst
}