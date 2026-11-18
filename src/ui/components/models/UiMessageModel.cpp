#include "UiMessageModel.h"

#include <QLocale>

#include "src/utils/AnimatedPicture.h"
#include "src/utils/AppPaths.h"
#include "src/shared/UsernamePolicy.h"
#include "src/utils/CardText.h"
#include "src/utils/MessageMarkup.h"
#include "src/model/User.h"
#include "src/model/Expressions.h"
#include "src/utils/AvatarStore.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/ModerationGlyphs.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QMutex>
#include <QPointer>
#include <QThreadPool>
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
#include "src/network/BlockedUsers.h"
#include "src/utils/TextSanitize.h"

#include <QJsonArray>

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

    /**
     * @brief The avatar cache files, read and written on worker threads one
     *        at a time: tens of megabytes, and a sync to disk, off the GUI thread.
     */
    QMutex& avatarFileLock() {
        static QMutex lock;
        return lock;
    }

    /** @brief Files being read now, by path, so none is written over before it is in; GUI thread only. */
    QHash<QString, int>& avatarFilesLoading() {
        static QHash<QString, int> loading;
        return loading;
    }

    /** @brief Reads one cache file, held to the same rules as what comes in. Any thread. */
    QHash<QString, QString> readAvatarFile(const QString& path, int most) {
        const QMutexLocker hold(&avatarFileLock());
        QHash<QString, QString> out;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return out; // none yet

        QTextStream in(&file);
        while (!in.atEnd() && out.size() < most) {
            const QString line = in.readLine(kMaxAvatarBase64 + 64);
            const qsizetype sep = line.indexOf(QLatin1Char('\t'));
            if (sep < 1) continue;

            const QString key = line.left(sep);
            const QString value = line.mid(sep + 1);
            if (fitsAvatarCache(key, value)) out.insert(key, value);
        }
        return out;
    }

    /** @brief Writes one cache file whole or not at all: a write cut short leaves the last good file. Any thread. */
    void writeAvatarFile(const QString& path, const QHash<QString, QString>& cache) {
        const QMutexLocker hold(&avatarFileLock());
        synapsys::utils::makePrivateDir(QFileInfo(path).absolutePath());

        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return;

        QTextStream out(&file);
        for (auto it = cache.constBegin(); it != cache.constEnd(); ++it)
            if (fitsAvatarCache(it.key(), it.value())) out << it.key() << "\t" << it.value() << "\n";
        out.flush();

        if (file.commit()) synapsys::utils::makePrivateFile(path);
    }

    /** @brief What the server holds a reflex's card to, as server/src/model/Reflex.h has it. */
    namespace reflexLimits {
        constexpr int kMaxButtons = 5;
        constexpr int kMaxMenuRoles = 25;
        constexpr int kMaxListed = 25;          ///< Roles a button or a dropdown is for.
        constexpr int kMaxMenuPlaceholder = 100;
        constexpr int kMaxButtonLabel = 40;
        constexpr int kMaxCardFields = 10;
        constexpr int kMaxFieldName = 64;
        constexpr int kMaxRenderedLength = 4000; ///< A title, a field's value or a footer, filled.
        constexpr int kMaxMarkText = 200;        ///< What a decision notes.
        constexpr int kMaxToken = 32;            ///< A colour's or a style's name.
    }

    /** @return At most @p most ids of @p ids, kept as the strings they were sent as. */
    QJsonArray firstIds(const QJsonValue& ids, int most) {
        QJsonArray out;
        for (const QJsonValue& v : ids.toArray()) {
            if (out.size() == most) break;
            out.append(v.toString().left(20));
        }
        return out;
    }
}

UiMessageModel::UiMessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
    // A new format, or midnight turning "Today" into "Yesterday", rewrites
    // every timestamp and separator.
    connect(&DateTimeFormat::instance(), &DateTimeFormat::changed, this, [this] {
        for (Stamp& s : stamps_) s.day = QDate();
        if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {TimestampRole, DaySeparatorRole, ShortTimeRole});
    });

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    connect(m_saveTimer, &QTimer::timeout, this, &UiMessageModel::saveProfilePictureCache);

    // Runs of blocked messages are worked out once per change of rows, before any view asks.
    const auto dirty = [this] { blockedDirty_ = true; };
    connect(this, &QAbstractItemModel::rowsInserted, this, dirty);
    connect(this, &QAbstractItemModel::rowsRemoved, this, dirty);
    connect(this, &QAbstractItemModel::rowsMoved, this, dirty);
    connect(this, &QAbstractItemModel::modelReset, this, dirty);
    connect(this, &QAbstractItemModel::layoutChanged, this, dirty);

    using synapsys::network::BlockedUsers;
    connect(&BlockedUsers::instance(), &BlockedUsers::changed, this, &UiMessageModel::blocksChanged);
    connect(&BlockedUsers::instance(), &BlockedUsers::displayChanged, this, &UiMessageModel::blocksChanged);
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

quint64 UiMessageModel::nextRevision() {
    // Shared by every list, so a delegate never takes one list's row for another's.
    static quint64 last = 0;
    return ++last;
}

UiMessageModel::Stamp UiMessageModel::freshStamp() {
    Stamp s;
    s.text = nextRevision();
    s.row = s.text;
    return s;
}

void UiMessageModel::touch(int row, bool words) {
    if (row < 0 || row >= stamps_.size()) return;
    Stamp& s = stamps_[row];
    s.row = nextRevision();
    if (!words) return;
    s.text = s.row;
    s.marked = false;
}

void UiMessageModel::forgetMarkup() {
    for (Stamp& s : stamps_) s.marked = false;
}

QDate UiMessageModel::localDayAt(int row) const {
    Stamp& s = stamps_[row];
    if (s.day.isNull()) s.day = m_messages[row].timestamp().toLocalTime().date();
    return s.day;
}

QJsonObject UiMessageModel::boundedReflexCard(const QJsonObject& card) {
    namespace L = reflexLimits;
    using synapsys::text::leftCodePoints;
    QJsonObject out = card;

    for (const char* key : { "title", "footer" })
        if (out.contains(QLatin1String(key))) out[QLatin1String(key)] = leftCodePoints(out.value(QLatin1String(key)).toString(), L::kMaxRenderedLength);
    for (const char* key : { "style", "color" })
        if (out.contains(QLatin1String(key))) out[QLatin1String(key)] = out.value(QLatin1String(key)).toString().left(L::kMaxToken);

    if (out.contains(QLatin1String("fields"))) {
        QJsonArray fields;
        for (const QJsonValue& v : card.value(QLatin1String("fields")).toArray()) {
            if (fields.size() == L::kMaxCardFields) break;
            const QJsonObject f = v.toObject();
            fields.append(QJsonObject{ { "name", leftCodePoints(f.value(QLatin1String("name")).toString(), L::kMaxFieldName) },
                                       { "value", leftCodePoints(f.value(QLatin1String("value")).toString(), L::kMaxRenderedLength) } });
        }
        out[QLatin1String("fields")] = fields;
    }

    if (out.contains(QLatin1String("buttons"))) {
        QJsonArray buttons;
        for (const QJsonValue& v : card.value(QLatin1String("buttons")).toArray()) {
            if (buttons.size() == L::kMaxButtons) break;
            QJsonObject b = v.toObject();
            b[QLatin1String("label")] = leftCodePoints(b.value(QLatin1String("label")).toString(), L::kMaxButtonLabel);
            b[QLatin1String("style")] = b.value(QLatin1String("style")).toString().left(L::kMaxToken);
            b[QLatin1String("roles")] = firstIds(b.value(QLatin1String("roles")), L::kMaxListed);
            buttons.append(b);
        }
        out[QLatin1String("buttons")] = buttons;
    }

    if (out.contains(QLatin1String("menu"))) {
        QJsonObject menu = out.value(QLatin1String("menu")).toObject();
        menu[QLatin1String("placeholder")] = leftCodePoints(menu.value(QLatin1String("placeholder")).toString(), L::kMaxMenuPlaceholder);
        menu[QLatin1String("roles")] = firstIds(menu.value(QLatin1String("roles")), L::kMaxMenuRoles);
        menu[QLatin1String("who")] = firstIds(menu.value(QLatin1String("who")), L::kMaxListed);
        out[QLatin1String("menu")] = menu;
    }

    if (out.contains(QLatin1String("decided"))) {
        QJsonObject decided = out.value(QLatin1String("decided")).toObject();
        if (decided.contains(QLatin1String("note")))
            decided[QLatin1String("note")] = leftCodePoints(decided.value(QLatin1String("note")).toString(), L::kMaxMarkText);
        out[QLatin1String("decided")] = decided;
    }
    return out;
}

Message UiMessageModel::admitted(const Message& msg) {
    if (msg.kind() != QLatin1String("rcard") || msg.card().isEmpty()) return msg;
    Message bounded = msg;
    bounded.setCard(boundedReflexCard(msg.card()));
    return bounded;
}

void UiMessageModel::indexAppended(int first) {
    // Rebuilt from scratch the next time it is asked for anyway: nothing to add to.
    if (rowIndexDirty_) return;
    for (int i = first; i < m_messages.size(); ++i)
        if (!m_messages[i].id().isEmpty()) rowById_.insert(m_messages[i].id(), i);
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
    if (!changed) return;

    // Mentions name people too: what is laid out from them is redone.
    textGeneration_ = nextRevision();
    emit contextChanged();
    if (rowCount() == 0) return;

    // Reply previews name people as well, so they are redone with the rest.
    emit dataChanged(index(0), index(rowCount() - 1),
                     {UsernameRole, ShownNameRole, ProfilePictureRole, BodyRole, ReplyPreviewRole});
}

void UiMessageModel::setUserRoles(const QHash<quint64, QVector<quint64>>& rolesByUserId) {
    if (rolesByUserId_ == rolesByUserId) return;
    rolesByUserId_ = rolesByUserId;
    authorColours_.clear();
    if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {AuthorColorRole});
    emit contextChanged();
}

namespace {
    /** @return Whether two role lists are the same, every field of every role. */
    bool sameRoles(const QVector<synapsys::model::RoleDef>& a, const QVector<synapsys::model::RoleDef>& b) {
        return std::equal(a.cbegin(), a.cend(), b.cbegin(), b.cend(), [](const auto& x, const auto& y) {
            return x.id == y.id && x.name == y.name && x.color == y.color && x.position == y.position
                && x.permissions == y.permissions && x.hoist == y.hoist && x.mentionable == y.mentionable && x.divider == y.divider;
        });
    }
}

void UiMessageModel::setRoles(const QVector<synapsys::model::RoleDef>& roles) {
    // The same list again, as a second list following this one is handed on every change: nothing to redo.
    if (sameRoles(roles_, roles)) return;
    roles_ = roles;
    authorColours_.clear();

    // Role mentions show their names and colours; what a role allows decides what this account may press.
    textGeneration_ = nextRevision();
    accountGeneration_ = textGeneration_;
    if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {AuthorColorRole});
    emit contextChanged();
}

QColor UiMessageModel::authorColor(quint64 userId) const {
    if (userId == 0 || roles_.isEmpty()) return {};
    if (auto it = authorColours_.constFind(userId); it != authorColours_.constEnd()) return *it;

    // The highest role with a colour colours the name.
    const auto heldIt = rolesByUserId_.constFind(userId);
    const QVector<quint64> none;
    const QVector<quint64>& held = heldIt == rolesByUserId_.constEnd() ? none : *heldIt;
    const bool owner = held.contains(synapsys::model::kOwnerRoleId);
    int bestPosition = -1;
    QColor best;

    for (const synapsys::model::RoleDef& r : roles_) {
        if (r.color == 0) continue;
        if (!(held.contains(r.id) || (owner && r.isOwner()))) continue;
        if (r.position > bestPosition) { bestPosition = r.position; best = QColor::fromRgb(r.color); }
    }

    // One per author: held to the roster's size, which bounds the ids that have roles.
    if (authorColours_.size() > 4 * kMaxCachedAvatars) authorColours_.clear();
    authorColours_.insert(userId, best);
    return best;
}

void UiMessageModel::setOwnUserId(quint64 userId) {
    if (ownUserId_ == userId) return;
    ownUserId_ = userId;
    blockedDirty_ = true;
    forgetMarkup();
    accountGeneration_ = nextRevision();
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {MentionsMeRole});
    emit contextChanged();
}

void UiMessageModel::setOwnRoles(const QVector<quint64>& roles) {
    if (ownRoles_ == roles) return;
    ownRoles_ = roles;
    forgetMarkup();
    accountGeneration_ = nextRevision();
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

QVariantMap UiMessageModel::forwardOf(const Message& msg, const QString& text, bool dm) {
    namespace fwd = synapsys::model::forward;

    // A personal note saved from a message: where from, as the note keeps it.
    if (msg.forward().value("saved").toBool()) return msg.forward().toVariantMap();

    const auto written = fwd::header(text);
    if (!written) return {};

    if (!dm) {
        const auto stamped = fwd::fromStamp(msg.forward());
        if (!stamped || !fwd::agree(*stamped, *written)) return {};
    }

    return QVariantMap{
        { QStringLiteral("dm"),        written->dm },
        { QStringLiteral("channelId"), written->dm ? QString() : QString::number(written->channelId) },
        { QStringLiteral("messageId"), written->dm ? QString() : QString::number(written->messageId) },
        { QStringLiteral("authorId"),  written->dm ? QString() : QString::number(written->authorId) },
        { QStringLiteral("sentMs"),    written->sentMs },
        { QStringLiteral("name"),      written->name }
    };
}

const UiMessageModel::Markup& UiMessageModel::markupAt(int row) const {
    Stamp& stamp = stamps_[row];
    if (stamp.marked) return stamp.markup;

    // Worked out once for the words as they are: touch() and forgetMarkup() say when to again.
    stamp.markup = Markup();
    stamp.marked = true;
    Markup& m = stamp.markup;
    const Message& msg = m_messages[row];

    // A card's content is its words, not text: no body, no files, no reply.
    if (synapsys::model::cards::isCardKind(msg.kind())) {
        m.cardWords = synapsys::utils::cards::wordsOf(msg);
        return m;
    }

    // A post's text is its body; its one picture is its cover, drawn with the title.
    if (msg.kind() == synapsys::model::posts::kPost) {
        const synapsys::model::posts::PostText post = synapsys::utils::cards::postOf(msg);
        m.postTitle = post.title;
        m.postLayout = static_cast<int>(post.layout);
        m.postConfirm = post.confirm;
        m.body = MessageMarkup::body(post.body);
        const auto pictures = MessageMarkup::attachments(post.body);
        if (!pictures.isEmpty()) m.previewImage = pictures.first();
        m.mentionsMe = ownUserId_ != 0 && MessageMarkup::mentionedUsers(m.body).contains(ownUserId_);
        return m;
    }

    // A forum post's body is a message's markup: pictures, files and all, under its title.
    // A media item's is what it shows, under its title, which stands for its words.
    const bool item = msg.kind() == synapsys::model::media::kMedia;
    const bool forum = msg.kind() == synapsys::model::forum::kForum;
    QString source = msg.content();
    if (forum) {
        const synapsys::model::posts::PostText post = synapsys::utils::cards::postOf(msg);
        m.postTitle = post.title;
        source = post.body;
    } else if (item) {
        source = synapsys::utils::cards::mediaOf(msg).body;
    }

    m.replyRef = MessageMarkup::replyRef(source);
    m.mentionsMe = ownUserId_ != 0 && MessageMarkup::replyPing(source) == ownUserId_;
    m.body = item ? synapsys::utils::cards::mediaOf(msg).title : MessageMarkup::body(source);
    m.attachments = MessageMarkup::attachments(source);

    // A sticker is all its message says, as the token on its own.
    if (!item && !forum) {
        const auto sticker = synapsys::model::expressions::stickerTokenPattern().match(MessageMarkup::body(msg.content()));
        m.stickerId = sticker.hasMatch() ? sticker.captured(1).toULongLong() : 0;
    }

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

    // A forward: where it came from, when that can be believed. In a channel
    // only what the server checked and stamped; in a DM the header is all
    // there is. Its mentions were someone else's and mark nobody here.
    // Only a forward believed so: words that merely begin like one ping as any message does.
    if (!item && !forum) m.forward = forwardOf(msg, source, repliesResolveLocally_);
    if (!m.forward.isEmpty()) return m;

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

    return m;
}

void UiMessageModel::setChannelNames(const QHash<QString, QString>& namesById) {
    if (channelNames_ == namesById) return;
    channelNames_ = namesById;
    textGeneration_ = nextRevision();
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

    // Neither who it was nor what they said.
    if (byBlocked(*parent)) {
        preview["state"] = QStringLiteral("blocked");
        return preview;
    }

    const QString author = shownNameFor(*parent);
    preview["state"]   = QStringLiteral("ready");
    preview["author"]  = author;

    // Worked out once per parent, not at every paint of the strip.
    const QString source = synapsys::utils::cards::summary(*parent);
    const QString language = QLocale().name();
    if (!excerpts_.contains(ref) && excerpts_.size() >= kMaxCachedExcerpts) excerpts_.clear();
    Excerpt& excerpt = excerpts_[ref];
    if (!excerpt.made || excerpt.generation != textGeneration_ || excerpt.language != language || excerpt.source != source) {
        excerpt.text = MessageDocument::plainExcerpt(source,
                                                [this](quint64 id) { return nameForUserId(id); }, 120,
                                                [this](quint64 id) { return nameForChannelId(id); },
                                                [this](quint64 id) { return nameForRoleId(id); });
        excerpt.source = source;
        excerpt.generation = textGeneration_;
        excerpt.language = language;
        excerpt.made = true;
    }
    preview["excerpt"] = excerpt.text;
    // No picture for a deleted account: the one made for its name stands for it, as for anyone without one.
    preview["avatar"]  = isFromDeletedAccount(*parent) ? QString() : profilePictureCache.value(usernameFor(*parent));
    preview["username"] = usernameFor(*parent);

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

    // Whether a forward's header needs the server's stamp to be believed changes with it.
    forgetMarkup();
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

QStringList UiMessageModel::unresolvedReplyRefs(int first, int last) const {
    QSet<QString> wanted;
    const int end = last < 0 ? static_cast<int>(m_messages.size()) : std::min(last + 1, static_cast<int>(m_messages.size()));
    for (int row = std::max(first, 0); row < end; ++row) {
        const QString ref = markupAt(row).replyRef;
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

    const int row = index.row();
    const Message &msg = m_messages[row];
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
        return markupAt(row).postTitle;

    case ForumStateRole:
        if (msg.kind() != synapsys::model::forum::kForum || msg.deleted()) return QVariant();
        return QVariant::fromValue(msg.card());

    case AnswerVotesRole:
        if (!answers_ || !msg.kind().isEmpty() || msg.deleted() || isDivider(msg)) return -1;
        return std::max(0, msg.answer().value(QStringLiteral("votes")).toInt());

    case AnswerVotedRole:
        return answers_ && msg.answer().value(QStringLiteral("voted")).toBool();

    case PostCoverRole: {
        if (msg.kind() != synapsys::model::posts::kPost || msg.deleted()) return QVariant();
        const auto& cover = markupAt(row).previewImage;
        return cover.id.isEmpty() ? QVariant() : QVariant::fromValue(cover);
    }

    case PostLayoutRole:
        if (msg.kind() != synapsys::model::posts::kPost || msg.deleted()) return QVariant();
        return markupAt(row).postLayout;

    case PostConfirmRole:
        return msg.kind() == synapsys::model::posts::kPost && !msg.deleted() && markupAt(row).postConfirm;

    case SendStateRole:
        return sendStates_.value(msg.id(), 0);

    case PostAcksRole:
        return postAcks_.value(msg.id());

    case CardRole: {
        if (!synapsys::model::cards::isCardKind(msg.kind()) || msg.deleted()) return QVariant();
        return QVariant::fromValue(QJsonObject{ {"kind", msg.kind()}, {"words", markupAt(row).cardWords},
                                                {"state", msg.card()} });
    }

    case ReflexCardRole:
        if (msg.kind() != QLatin1String("rcard") || msg.deleted() || msg.card().isEmpty()) return QVariant();
        return QVariant::fromValue(msg.card());

    case DividerRole: return isDivider(msg);
    case PinnedRole: return msg.pinned();
    case ReactionsRole: {
        // Someone blocked is neither counted nor named; a reaction only they gave is not there.
        const auto& blocks = synapsys::network::BlockedUsers::instance();
        if (blocks.isEmpty()) return QVariant::fromValue(msg.reactions());

        QVector<synapsys::model::Reaction> shown;
        for (synapsys::model::Reaction r : msg.reactions()) {
            r.users.erase(std::remove_if(r.users.begin(), r.users.end(), [&](quint64 id) {
                return id != ownUserId_ && blocks.contains(QString::number(id));
            }), r.users.end());
            if (!r.users.isEmpty()) shown.append(r);
        }
        return QVariant::fromValue(shown);
    }

    case BlockedRole: return static_cast<int>(blockedAt(row));
    case BlockedCountRole: {
        const Blocked state = blockedAt(row);
        return state == Blocked::Folded || state == Blocked::ShownHead ? blockedLength_[row] : 0;
    }
    case ThreadIdRole: return msg.threadId();

    case StickerRole: return QVariant::fromValue<quint64>(markupAt(row).stickerId);

    case NoticeTargetRole: return msg.kind() == QLatin1String("pin") ? msg.target() : QString();
    case CallOutcomeRole: return msg.kind() == QLatin1String("call") ? msg.target() : QString();
    case DeviceChangeRole: return msg.kind() == QLatin1String("device") ? msg.target() : QString();
    case TimestampRole: return DateTimeFormat::instance().messageTimestamp(msg.timestamp().toLocalTime());
    case ShortTimeRole: return DateTimeFormat::instance().formatTime(msg.timestamp().toLocalTime().time());
    case ContinuationRole: return continuesPrevious(row);
    case NewMessagesRole: return !newMessagesId_.isEmpty() && msg.id() == newMessagesId_;

    case DaySeparatorRole: {
        // Above the first message of each day, dividers aside; answers are in their own order, under no day.
        // A hub's waiting posts sit under their own "Waiting to send" line (17g-5).
        if (isDivider(msg) || answers_ || msg.id().startsWith(QLatin1String("hubwait-"))) return QString();
        const QDate day = localDayAt(row);
        for (int i = row - 1; i >= 0; --i) {
            if (isDivider(m_messages[i])) continue;
            if (localDayAt(i) == day) return QString();
            break;
        }
        return DateTimeFormat::instance().daySeparator(day);
    }

    case ProfilePictureRole:
        if (msg.userId() == Message::kReflexAuthorId) {
            const QString own = msg.personaPicture().isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(msg.personaPicture());
            return own.isEmpty() ? reflexAvatar() : own;
        }
        return isFromDeletedAccount(msg) ? QString() : profilePictureCache.value(usernameFor(msg), QString());

    case MessageIdRole:  return msg.id();
    case EditedRole:     return msg.edited();
    case DeletedRole:    return msg.deleted();
    case AuthorRoleRole: return msg.authorRole();
    case MentionEveryoneRole: return msg.mentionEveryone();
    case MentionRolesRole: return QVariant::fromValue(msg.mentionRoles());
    case AuthorColorRole: return msg.userId() == Message::kReflexAuthorId ? QVariant() : authorColor(msg.userId());
    case UserIdRole:     return QVariant::fromValue<quint64>(msg.userId());
    case BodyRole:           return markupAt(row).body;
    case ForwardRole: {
        const QVariantMap& from = markupAt(row).forward;
        return from.isEmpty() ? QVariant() : QVariant(from);
    }
    case MentionsMeRole:     return markupAt(row).mentionsMe;
    case ReplyRefRole:       return markupAt(row).replyRef;
    case AttachmentsRole:    return QVariant::fromValue(markupAt(row).attachments);
    case FilesRole:          return QVariant::fromValue(markupAt(row).files);
    case PostersRole:        return QVariant::fromValue(markupAt(row).posters);
    case RevisionRole:       return QVariant::fromValue<quint64>(stamps_[row].row);
    case TextRevisionRole:   return QVariant::fromValue<quint64>(stamps_[row].text);

    case LinkPreviewRole: {
        const MessageMarkup::LinkPreview& p = markupAt(row).preview;
        if (!p.isValid()) return QVariantMap();
        return QVariantMap{ {"url", p.url}, {"site", MessageMarkup::previewSiteLine(p)}, {"title", p.title}, {"description", p.description} };
    }

    case LinkPreviewImageRole: {
        if (msg.kind() == synapsys::model::posts::kPost) return QVariant();
        const auto& image = markupAt(row).previewImage;
        return image.id.isEmpty() ? QVariant() : QVariant::fromValue(image);
    }

    case ReplyPreviewRole: {
        const QString ref = markupAt(row).replyRef;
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
    // Each answer stands on its own, its author named.
    if (answers_) return false;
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
    if (!markupAt(row).replyRef.isEmpty()) return false;

    const qint64 gap = above.timestamp().secsTo(msg.timestamp());
    if (gap < 0 || gap > kContinuationSeconds) return false;
    return localDayAt(row - 1) == localDayAt(row);
}

void UiMessageModel::addMessage(const Message &msg) {
    if (msg.deleted()) return;

    askForReflexPictures({ msg });
    const int row = static_cast<int>(m_messages.size());
    beginInsertRows(QModelIndex(), row, row);
    m_messages.append(admitted(msg));
    stamps_.append(freshStamp());
    indexAppended(row);
    endInsertRows();
}

bool UiMessageModel::replaceMessage(const Message& msg) {
    const int row = rowForMessageId(msg.id());
    if (row < 0 || msg.deleted()) return false;
    m_messages[row] = admitted(msg);
    touch(row, true);
    emit dataChanged(index(row), index(row));
    return true;
}

void UiMessageModel::setMessages(const QList<Message> &messages) {
    askForReflexPictures(messages);
    beginResetModel();
    m_messages.clear();
    stamps_.clear();
    for (const Message& m : messages) {
        if (m.deleted()) continue;
        m_messages.append(admitted(m));
        stamps_.append(freshStamp());
    }
    rowIndexDirty_ = true;
    blockedOpened_.clear();
    endResetModel();
}

void UiMessageModel::clear() {
    beginResetModel();
    m_messages.clear();
    stamps_.clear();
    rowIndexDirty_ = true;
    blockedOpened_.clear();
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

    // Read on a worker and merged when it is in. What was learned meanwhile is
    // newer than the file and stays; a scope changed meanwhile takes nothing.
    ++avatarFilesLoading()[path];
    const QPointer<UiMessageModel> self(this);
    const QString scope = avatarScope_;
    const int most = kMaxCachedAvatars;
    QThreadPool::globalInstance()->start([self, path, scope, most] {
        QHash<QString, QString> read = readAvatarFile(path, most);
        QCoreApplication* app = QCoreApplication::instance();
        if (!app) return;

        QMetaObject::invokeMethod(app, [self, path, scope, read = std::move(read)] {
            if (--avatarFilesLoading()[path] <= 0) avatarFilesLoading().remove(path);
            if (!self || self->avatarScope_ != scope || read.isEmpty()) return;

            bool added = false;
            for (auto it = read.constBegin(); it != read.constEnd(); ++it) {
                if (self->profilePictureCache.contains(it.key()) || self->profilePictureCache.size() >= kMaxCachedAvatars) continue;
                self->profilePictureCache.insert(it.key(), it.value());
                added = true;
            }
            if (!added) return;

            if (self->rowCount() > 0) emit self->dataChanged(self->index(0), self->index(self->rowCount() - 1), {ProfilePictureRole});
            emit self->contextChanged();
        }, Qt::QueuedConnection);
    });
}

void UiMessageModel::saveProfilePictureCache() {
    const QString path = profilePictureCachePath(avatarScope_);
    if (path.isEmpty()) return;

    // Not over a file still being read: what it holds is not in the cache yet.
    if (avatarFilesLoading().value(path) > 0) {
        if (savesAvatars_) scheduleProfilePictureCacheSave();
        return;
    }

    // Written from a copy on a worker; the application waits for it before it ends.
    const QHash<QString, QString> cache = profilePictureCache;
    QThreadPool::globalInstance()->start([path, cache] { writeAvatarFile(path, cache); });
}

void UiMessageModel::prependMessages(const QList<Message>& all) {
    QList<Message> messages;
    for (const Message& m : all)
        if (!m.deleted()) messages.append(admitted(m));
    if (messages.isEmpty()) return;
    askForReflexPictures(messages);

    QList<Stamp> stamps;
    stamps.reserve(messages.size() + stamps_.size());
    for (qsizetype i = 0; i < messages.size(); ++i) stamps.append(freshStamp());

    beginInsertRows(QModelIndex(), 0, messages.size() - 1);
    m_messages = messages + m_messages;
    stamps_ = stamps + stamps_;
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
            touch(i, true);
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
        stamps_.removeAt(row);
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
        if (!m.deleted() && rowForMessageId(m.id()) < 0) fresh.append(admitted(m));
    if (fresh.isEmpty()) return;
    askForReflexPictures(fresh);

    const int first = static_cast<int>(m_messages.size());
    beginInsertRows(QModelIndex(), first, first + fresh.size() - 1);
    m_messages.append(fresh);
    for (qsizetype i = 0; i < fresh.size(); ++i) stamps_.append(freshStamp());
    indexAppended(first);
    endInsertRows();
}

void UiMessageModel::trimToNewest(int keep) {
    const int drop = static_cast<int>(m_messages.size()) - std::max(keep, 1);
    if (drop <= 0) return;

    // The line goes with its row: it is above what is loaded now.
    const int line = hasNewMessages() ? newMessagesRow() : -1;
    if (line >= 0 && line < drop) newMessagesAbove_ = true;

    beginRemoveRows(QModelIndex(), 0, drop - 1);
    m_messages.remove(0, drop);
    stamps_.remove(0, drop);
    rowIndexDirty_ = true;
    endRemoveRows();

    // The first row opens the list now: its separator and its name.
    const QModelIndex first = index(0);
    emit dataChanged(first, first, {DaySeparatorRole, ContinuationRole});

    // Parents fetched for replies are kept for the replies still here only.
    constexpr int kPruneAbove = 500;
    if (referenced_.size() > kPruneAbove || missingRefs_.size() > kPruneAbove) {
        QSet<QString> used;
        for (int row = 0; row < m_messages.size(); ++row) {
            const QString ref = markupAt(row).replyRef;
            if (!ref.isEmpty()) used.insert(ref);
        }

        for (auto it = referenced_.begin(); it != referenced_.end();) it = used.contains(it.key()) ? std::next(it) : referenced_.erase(it);
        for (auto it = missingRefs_.begin(); it != missingRefs_.end();) it = used.contains(*it) ? std::next(it) : missingRefs_.erase(it);
    }

    if (line >= 0 && line < drop) emit newMessagesLineChanged();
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
    touch(row);
    const QModelIndex at_ = index(row);
    emit dataChanged(at_, at_, {PinnedRole, ContinuationRole});
}

void UiMessageModel::setSendState(const QString& messageId, int state) {
    if (messageId.isEmpty() || sendStates_.value(messageId, 0) == state) return;
    sendStates_.insert(messageId, state);
    while (sendStates_.size() > 4096) sendStates_.erase(sendStates_.begin());

    const int row = rowForMessageId(messageId);
    if (row < 0) return;
    touch(row);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {SendStateRole});
}

void UiMessageModel::refreshSendStates() {
    // A linked server's link went up or down (17g-2b): every row with a send state may draw its line differently.
    for (auto it = sendStates_.constBegin(); it != sendStates_.constEnd(); ++it) {
        const int row = rowForMessageId(it.key());
        if (row < 0) continue;
        touch(row);
        const QModelIndex at = index(row);
        emit dataChanged(at, at, {SendStateRole});
    }
}

void UiMessageModel::setPostAcks(const QString& messageId, const QJsonObject& acks) {
    if (postAcks_.value(messageId) == acks) return;
    postAcks_.insert(messageId, acks);

    const int row = rowForMessageId(messageId);
    if (row < 0) return;
    touch(row);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {PostAcksRole});
}

void UiMessageModel::setThreadOf(const QString& messageId, const QString& threadId) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || m_messages[row].threadId() == threadId) return;

    m_messages[row].setThreadId(threadId);
    touch(row);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ThreadIdRole});
}

void UiMessageModel::refreshThreadChips() {
    // A post's foot says how many have commented, and is laid out by it.
    for (int row = 0; row < m_messages.size(); ++row) {
        if (m_messages[row].threadId().isEmpty()) continue;
        touch(row);
        emit dataChanged(index(row), index(row), {ThreadChipRole});
    }
}

bool UiMessageModel::setReaction(const QString& messageId, const QString& key, quint64 userId, bool on) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || !m_messages[row].setReaction(key, userId, on)) return false;

    touch(row);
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
    touch(row);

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
    touch(row);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {CardRole});
    return true;
}

bool UiMessageModel::setReflexDecided(const QString& messageId, const QJsonObject& decided) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || m_messages[row].kind() != QLatin1String("rcard")) return false;
    QJsonObject card = m_messages[row].card();
    if (card.value("decided").toObject() == decided) return true;

    // None: the decision was taken back, and the buttons are live again.
    if (decided.isEmpty()) card.remove(QStringLiteral("decided"));
    else card["decided"] = decided;
    m_messages[row].setCard(boundedReflexCard(card));
    touch(row);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ReflexCardRole});
    return true;
}

bool UiMessageModel::setForumState(const QString& messageId, const QJsonObject& state) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || m_messages[row].kind() != synapsys::model::forum::kForum || state.isEmpty()) return false;
    if (m_messages[row].card() == state) return true;

    m_messages[row].setCard(state);
    touch(row);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ForumStateRole});
    return true;
}

void UiMessageModel::setAnswers(bool on) {
    if (on == answers_) return;

    beginResetModel();
    answers_ = on;
    for (int row = 0; row < stamps_.size(); ++row) stamps_[row] = freshStamp();
    endResetModel();
}

bool UiMessageModel::setAnswerVotes(const QString& messageId, int votes, std::optional<bool> voted) {
    const int row = rowForMessageId(messageId);
    if (row < 0 || !m_messages[row].kind().isEmpty()) return false;

    QJsonObject answer = m_messages[row].answer();
    answer[QStringLiteral("votes")] = std::max(0, votes);
    if (voted) answer[QStringLiteral("voted")] = *voted;
    if (answer == m_messages[row].answer()) return true;

    m_messages[row].setAnswer(answer);
    touch(row);
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {AnswerVotesRole, AnswerVotedRole});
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
// --- Blocked people ----------------------------------------------------------

bool UiMessageModel::byBlocked(const Message& msg) const {
    // A line across the conversation, such as a moderator's notice, is never theirs to hide.
    const quint64 author = msg.userId();
    if (isDivider(msg) || author == 0 || author == Message::kReflexAuthorId || author == ownUserId_) return false;
    if (blockedTest_) return blockedTest_(author);

    return synapsys::network::BlockedUsers::instance().contains(QString::number(author));
}

void UiMessageModel::ensureBlockedRuns() const {
    if (!blockedDirty_) return;
    blockedDirty_ = false;

    const int n = static_cast<int>(m_messages.size());
    blockedHead_.assign(n, -1);
    blockedLength_.assign(n, 0);
    blockedOpen_.assign(n, false);
    if (synapsys::network::BlockedUsers::instance().isEmpty()) return;

    // One pass: each run once, so a long run costs no more than its length.
    for (int i = 0; i < n;) {
        if (!byBlocked(m_messages[i])) {
            ++i;
            continue;
        }

        int end = i;
        bool open = false;
        while (end < n && byBlocked(m_messages[end])) {
            open = open || blockedOpened_.contains(m_messages[end].id());
            blockedHead_[end] = i;
            ++end;
        }

        blockedLength_[i] = end - i;
        blockedOpen_[i] = open;
        i = end;
    }
}

UiMessageModel::Blocked UiMessageModel::blockedAt(int row) const {
    ensureBlockedRuns();
    if (row < 0 || row >= static_cast<int>(blockedHead_.size())) return Blocked::None;

    const int head = blockedHead_[row];
    if (head < 0) return Blocked::None;

    using synapsys::network::BlockedUsers;
    if (BlockedUsers::instance().display() == BlockedUsers::Display::Hidden) return Blocked::Gone;
    if (blockedOpen_[head]) return row == head ? Blocked::ShownHead : Blocked::Shown;
    return row == head ? Blocked::Folded : Blocked::Gone;
}

void UiMessageModel::toggleBlockedRun(int row) {
    ensureBlockedRuns();
    if (row < 0 || row >= static_cast<int>(blockedHead_.size()) || blockedHead_[row] < 0) return;

    const int head = blockedHead_[row];
    const int last = head + blockedLength_[head] - 1;
    const bool open = !blockedOpen_[head];

    for (int i = head; i <= last; ++i) {
        if (open) blockedOpened_.insert(m_messages[i].id());
        else blockedOpened_.remove(m_messages[i].id());
    }

    blockedDirty_ = true;
    emit dataChanged(index(head), index(last), {BlockedRole, BlockedCountRole});
}

void UiMessageModel::blocksChanged() {
    blockedDirty_ = true;

    // Every row: whose messages, reactions and quoted replies hide changed.
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {BlockedRole, BlockedCountRole, ReactionsRole, ReplyPreviewRole});
}
