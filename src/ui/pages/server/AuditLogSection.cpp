#include "AuditLogSection.h"
#include "PermissionNames.h"

#include "src/model/Role.h"
#include "src/ui/components/elements/FlowLayout/FlowRow.h"
#include "src/ui/components/models/AdminUserModel.h"
#include "src/utils/DateTimeFormat.h"
#include "src/model/Expressions.h"
#include "src/utils/TextSanitize.h"

#include <QRegularExpression>
#include <QAbstractItemModel>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    /** @brief How many entries one page asks for, and the most one page may add. */
    constexpr int kPageSize = 50;

    /** @brief Most entries kept and shown at once; paging stops there. */
    constexpr int kMaxEntries = 2000;

    /** @brief Longest a name or a label is shown, in characters. */
    constexpr qsizetype kMaxShown = 100;

    /** @brief The console's actor id, as the server sends it; see AuditEntry.h on the server. */
    const QString kConsoleId = QStringLiteral("2");

    QString tr(const char* key) {
        return QCoreApplication::translate("AuditLogSection", key);
    }

    /**
     * @brief Someone's own text as it may be shown.
     *
     * On one line, so a name cannot start a line of its own that passes for
     * another entry: control characters, CR and LF, U+0085, U+2028 and
     * U+2029 become a space. Without the invisible format characters
     * (Unicode Cf, U+061C and the bidi controls among them) that turn text
     * around or hide it, so a name cannot pass for another. And cut short
     * when far too long, between characters, never through a surrogate pair.
     */
    QString clean(const QString& text) {
        bool cut = false;
        QString out = synapsys::text::leftCodePoints(synapsys::text::withoutControls(text), kMaxShown, &cut);
        if (cut) out += QStringLiteral("…");
        return out;
    }

    /**
     * @brief A person, as an entry names them.
     * @param person As the server sent it.
     * @param subject True at the start of a sentence, where some words take a capital.
     */
    QString who(const QJsonObject& person, bool subject) {
        if (person["console"].toBool()) return subject ? tr("label.auditConsoleActor") : tr("label.auditConsole");

        // Someone this reader may not be told of, such as whose message went
        // in a channel they cannot see.
        if (person["hidden"].toBool()) return subject ? tr("label.auditSomeone") : tr("label.auditSomeoneObject");

        const QString name = clean(person["name"].toString());
        if (!name.isEmpty()) return name;

        // An account deleted with its metadata keeps a few digits of a random
        // alias, so that what it did still reads as one account. Shown only
        // if it is that and nothing else.
        static const QRegularExpression aliasShape(QStringLiteral("\\A[0-9A-F]{1,6}\\z"));
        const QString alias = person["alias"].toString();
        if (person["forgotten"].toBool() && aliasShape.match(alias).hasMatch())
            return (subject ? tr("label.auditForgottenAccount") : tr("label.auditForgottenAccountObject")).arg(alias);
        return subject ? tr("label.auditDeletedAccount") : tr("label.auditDeletedAccountObject");
    }

    /**
     * @brief A channel or category as the object of a sentence, as the server let this reader know it.
     *
     * Only ever used as what something was done to, so one form serves
     * every language: "created %2", not "in %2".
     *
     * @param ref As the server sent it.
     * @param category True for a category.
     * @param markDeleted False where the sentence says it was deleted already.
     */
    QString place(const QJsonObject& ref, bool category, bool markDeleted = true) {
        if (ref["hidden"].toBool()) return category ? tr("label.auditHiddenCategory") : tr("label.auditHiddenChannel");

        const QString name = clean(ref["name"].toString());
        if (name.isEmpty()) {
            if (!markDeleted) return category ? tr("label.auditSomeCategory") : tr("label.auditSomeChannel");
            return category ? tr("label.auditDeletedCategory") : tr("label.auditDeletedChannel");
        }

        const QString named = category ? tr("label.auditCategoryNamed").arg(name) : QStringLiteral("#") + name;
        return ref["deleted"].toBool() && markDeleted ? tr("label.auditDeletedNamed").arg(named) : named;
    }

    /** @brief A channel or category after a label, as in "Category: Text". */
    QString bare(const QJsonObject& ref, bool category) {
        if (ref["hidden"].toBool()) return tr("label.auditBareHidden");
        const QString name = clean(ref["name"].toString());
        if (name.isEmpty()) return tr("label.auditBareDeleted");
        const QString named = category ? name : QStringLiteral("#") + name;
        return ref["deleted"].toBool() ? tr("label.auditDeletedNamed").arg(named) : named;
    }

    /** @brief A role, by the name it has or had. */
    QString roleName(const QJsonObject& role) {
        const QString name = clean(role["name"].toString());
        return name.isEmpty() ? tr("label.auditUnknownRole") : name;
    }

    /** @brief The target, whatever kind it is, as the object of the sentence. */
    QString target(const QJsonObject& entry) {
        const QJsonObject t = entry["target"].toObject();
        // What a deletion was done to is gone by now; the sentence says so.
        const bool deletion = entry["action"].toString().endsWith(QLatin1String(".delete"));
        switch (entry["targetKind"].toInt()) {
            case 1: return who(t, false);
            case 2: return roleName(t);
            case 3: return place(t, false, !deletion);
            case 4: return place(t, true, !deletion);
            default: return QString();
        }
    }

    /** @brief A set of permissions sent as decimal text. */
    quint64 bits(const QJsonValue& value) {
        return value.toString().toULongLong() & synapsys::model::kAllPermissions;
    }

    /** @brief The line for a set of permissions, or nothing for none. */
    void addPermissions(QStringList& lines, const char* key, quint64 set) {
        if (set) lines << tr(key).arg(synapsys::ui::permissionList(set));
    }
}

AuditLogSection::AuditLogSection(QAbstractItemModel* members, QWidget* parent)
    : QWidget(parent), members_(members) {
    setObjectName("auditLogSection");

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);

    // The filters: what kind of action, and who did it; each with its label, on as many lines as the width needs.
    auto* filters = new FlowRow(this, 8);
    filters->setObjectName("auditFilters");

    groupLabel_ = new QLabel(this);
    group_ = new QComboBox(this);
    group_->setObjectName("auditGroup");

    actorLabel_ = new QLabel(this);
    actor_ = new QComboBox(this);
    actor_->setObjectName("auditActor");
    actor_->setMinimumContentsLength(14);
    actor_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);

    refresh_ = new QPushButton(this);
    refresh_->setObjectName("auditRefresh");
    refresh_->setProperty("class", "secondary");

    const auto pair = [this, filters](QLabel* label, QComboBox* box) {
        auto* together = new QWidget(filters);
        together->setObjectName("auditFilter");
        auto* row = new QHBoxLayout(together);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        label->setParent(together);
        box->setParent(together);
        row->addWidget(label);
        row->addWidget(box);
        filters->addWidget(together);
    };
    pair(groupLabel_, group_);
    pair(actorLabel_, actor_);
    refresh_->setParent(filters);
    filters->addWidget(refresh_);
    v->addWidget(filters);

    auto* list = new QFrame(this);
    list->setObjectName("auditList");
    rows_ = new QVBoxLayout(list);
    rows_->setContentsMargins(6, 6, 6, 6);
    rows_->setSpacing(4);

    status_ = new QLabel(list);
    status_->setObjectName("memberNote");
    status_->setAlignment(Qt::AlignCenter);
    status_->setWordWrap(true);
    rows_->addWidget(status_);
    v->addWidget(list);

    more_ = new QPushButton(this);
    more_->setObjectName("auditMore");
    more_->setProperty("class", "secondary");
    more_->setVisible(false);
    v->addWidget(more_, 0, Qt::AlignHCenter);
    v->addStretch(1);

    for (const char* group : { "", "members", "roles", "channels", "invites", "messages", "settings", "expressions", "reflexes" })
        group_->addItem(QString(), QString::fromLatin1(group));

    retranslate();
    fillActors();

    connect(group_, &QComboBox::currentIndexChanged, this, &AuditLogSection::reload);
    connect(actor_, &QComboBox::currentIndexChanged, this, &AuditLogSection::reload);
    connect(refresh_, &QPushButton::clicked, this, &AuditLogSection::reload);
    connect(more_, &QPushButton::clicked, this, &AuditLogSection::loadMore);

    // Members joining, leaving or renamed: the list of who did it is filled
    // again once for all of a burst; a new picture changes nothing in it.
    if (members_) {
        auto* refill = new QTimer(this);
        refill->setSingleShot(true);
        refill->setInterval(0);
        connect(refill, &QTimer::timeout, this, &AuditLogSection::fillActors);
        const auto later = [refill] { refill->start(); };
        connect(members_, &QAbstractItemModel::modelReset, refill, later);
        connect(members_, &QAbstractItemModel::rowsInserted, refill, later);
        connect(members_, &QAbstractItemModel::rowsRemoved, refill, later);
        connect(members_, &QAbstractItemModel::dataChanged, refill,
                [refill](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (roles.size() == 1 && roles.first() == AdminUserModel::AvatarRole) return;
            refill->start();
        });
    }
}

void AuditLogSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!loaded_) reload();
}

void AuditLogSection::reload() {
    loaded_ = true;
    request(QString());
}

void AuditLogSection::loadMore() {
    if (entries_.isEmpty() || !pending_.isEmpty() || entries_.size() >= kMaxEntries) return;

    // Paged by the id of the oldest entry shown; without one there is no
    // "older than" to ask for, and asking for nothing would start again.
    const QString before = entries_.last()["id"].toString();
    if (before.isEmpty()) return;
    request(before);
}

void AuditLogSection::request(const QString& before) {
    // Each request has a reference of its own; an answer to an older one,
    // under filters since changed, is dropped when it comes.
    pending_ = QStringLiteral("audit-%1").arg(++requests_);
    pendingAppends_ = !before.isEmpty();
    failed_ = false;

    QJsonObject query{ {"ref", pending_}, {"limit", kPageSize} };
    const QString group = group_->currentData().toString();
    const QString actor = actor_->currentData().toString();

    if (!group.isEmpty()) query["group"] = group;
    if (!actor.isEmpty()) query["actorId"] = actor;
    if (!before.isEmpty()) query["before"] = before;

    more_->setEnabled(false);
    updateStatus();
    emit requestAuditLog(query);
}

void AuditLogSection::onPage(const QJsonObject& response) {
    if (pending_.isEmpty() || response["ref"].toString() != pending_) return;
    pending_.clear();
    const bool append = pendingAppends_;

    if (response.contains("error")) {
        failed_ = true;
        if (!append) {
            entries_.clear();
            rebuildRows();
        }
        hasMore_ = false;
        more_->setVisible(false);
        updateStatus();
        return;
    }

    if (!append) entries_.clear();

    // No more than a page was asked for, and no more than kMaxEntries are
    // kept: a server sending more is not given the memory, or the widgets.
    // An entry without a string id cannot be paged from and is left out.
    QVector<QJsonObject> page;
    for (const QJsonValue& v : response["entries"].toArray()) {
        if (page.size() >= kPageSize || entries_.size() + page.size() >= kMaxEntries) break;
        if (!v.isObject()) continue;
        const QJsonObject e = v.toObject();
        if (!e["id"].isString() || e["id"].toString().isEmpty()) continue;
        page.append(e);
    }

    entries_ += page;
    if (append) for (const QJsonObject& e : page) addRow(e);
    else rebuildRows();

    hasMore_ = response["hasMore"].toBool() && !page.isEmpty() && entries_.size() < kMaxEntries;
    more_->setVisible(hasMore_);
    more_->setEnabled(true);
    updateStatus();
}

void AuditLogSection::rebuildRows() {
    // The status line stays first; every row below it goes.
    while (rows_->count() > 1) {
        QLayoutItem* item = rows_->takeAt(1);
        if (QWidget* w = item->widget()) delete w;
        delete item;
    }

    for (const QJsonObject& e : entries_) addRow(e);
}

void AuditLogSection::addRow(const QJsonObject& entry) {
    auto* row = new QFrame(this);
    row->setObjectName("auditRow");
    auto* v = new QVBoxLayout(row);
    v->setContentsMargins(12, 8, 12, 8);
    v->setSpacing(2);

    // Plain text, every one: the names in them are whatever people typed.
    auto* top = new QHBoxLayout;
    auto* what = new QLabel(row);
    what->setObjectName("auditSummary");
    what->setTextFormat(Qt::PlainText);
    what->setWordWrap(true);
    what->setText(summary(entry));

    auto* when = new QLabel(row);
    when->setObjectName("auditTime");
    when->setTextFormat(Qt::PlainText);

    const QDateTime at = QDateTime::fromString(entry["at"].toString(), Qt::ISODateWithMs).toLocalTime();
    if (at.isValid())
        when->setText(QStringLiteral("%1 %2").arg(DateTimeFormat::instance().formatDate(at.date()),
                                                  DateTimeFormat::instance().formatTime(at.time())));

    top->addWidget(what, 1);
    top->addWidget(when, 0, Qt::AlignTop);
    v->addLayout(top);

    const QStringList lines = detailLines(entry);
    if (!lines.isEmpty()) {
        auto* details = new QLabel(row);
        details->setObjectName("auditDetails");
        details->setTextFormat(Qt::PlainText);
        details->setWordWrap(true);
        details->setText(lines.join(QLatin1Char('\n')));
        v->addWidget(details);
    }
    rows_->addWidget(row);
}

void AuditLogSection::updateStatus() {
    QString text;
    if (!pending_.isEmpty() && !pendingAppends_) text = tr("label.auditLoading");
    else if (failed_) text = tr("label.auditLoadFailed");
    else if (entries_.isEmpty())
        text = group_->currentIndex() > 0 || actor_->currentIndex() > 0 ? tr("label.auditNothingMatches")
                                                                         : tr("label.auditNothingYet");

    status_->setText(text);
    status_->setVisible(!text.isEmpty());
}

void AuditLogSection::fillActors() {
    const QString chosen = actor_->currentData().toString();
    QList<QPair<QString, QString>> people;

    if (members_) {
        for (int r = 0; r < members_->rowCount(); ++r) {
            const QModelIndex i = members_->index(r, 0);
            const QString id = QString::number(i.data(AdminUserModel::UserIdRole).toLongLong());
            const QString name = clean(i.data(Qt::DisplayRole).toString());
            if (!name.isEmpty() && id != QStringLiteral("0")) people.append({ name, id });
        }
    }
    std::sort(people.begin(), people.end(), [](const auto& a, const auto& b) {
        return QString::localeAwareCompare(a.first, b.first) < 0;
    });

    // Rebuilt without asking for the log again: the choice stays what it was.
    const QSignalBlocker block(actor_);
    actor_->clear();
    actor_->addItem(tr("label.auditAnyone"), QString());
    actor_->addItem(tr("label.auditConsole"), kConsoleId);
    for (const auto& [name, id] : people) actor_->addItem(name, id);
    const int index = actor_->findData(chosen);
    actor_->setCurrentIndex(index >= 0 ? index : 0);
}

void AuditLogSection::retranslate() {
    groupLabel_->setText(tr("label.auditFilterAction"));
    actorLabel_->setText(tr("label.auditFilterActor"));
    refresh_->setText(tr("button.auditRefresh"));
    more_->setText(tr("button.auditLoadMore"));

    const char* groups[] = { "label.auditAllActions", "label.auditGroupMembers", "label.auditGroupRoles",
                             "label.auditGroupChannels", "label.auditGroupInvites", "label.auditGroupMessages",
                             "label.auditGroupSettings", "label.auditGroupExpressions", "label.auditGroupReflexes" };
    for (int i = 0; i < group_->count() && i < 9; ++i) group_->setItemText(i, tr(groups[i]));

    if (actor_->count() >= 2) {
        actor_->setItemText(0, tr("label.auditAnyone"));
        actor_->setItemText(1, tr("label.auditConsole"));
    }
    updateStatus();
}

void AuditLogSection::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        retranslate();
        rebuildRows();
    }
    QWidget::changeEvent(event);
}

QString AuditLogSection::moment(const QJsonValue& msText) {
    const qint64 ms = msText.toString().toLongLong();
    if (ms <= 0) return QStringLiteral("?");
    const QDateTime at = QDateTime::fromMSecsSinceEpoch(ms).toLocalTime();
    return QStringLiteral("%1 %2").arg(DateTimeFormat::instance().formatDate(at.date()), DateTimeFormat::instance().formatTime(at.time()));
}

QString AuditLogSection::slowLength(int seconds) {
    if (seconds <= 0) return tr("audit.detail.slowOff");
    if (seconds < 60) return tr("audit.detail.seconds").arg(seconds);
    if (seconds < 3600) return tr("audit.detail.minutes").arg(seconds / 60);
    return tr("audit.detail.hours").arg(seconds / 3600);
}

QString AuditLogSection::summary(const QJsonObject& entry) {
    const QString action = entry["action"].toString();
    const QString actor = who(entry["actor"].toObject(), true);
    const QJsonObject d = entry["details"].toObject();

    if (action == QLatin1String("member.role_add") || action == QLatin1String("member.role_remove")) {
        const QString key = QStringLiteral("audit.") + action;
        return tr(key.toLatin1().constData()).arg(actor, target(entry), roleName(d["role"].toObject()));
    }

    // Reflexes, by the name they had: changed by someone, or acting for whoever saved them last.
    if (action.startsWith(QLatin1String("reflex."))) {
        const QString reflex = clean(d["reflex"].toObject()["name"].toString());
        if (action == QLatin1String("reflex.pause_all")) return tr("audit.reflex.pause_all").arg(actor);
        if (action == QLatin1String("reflex.resume_all")) return tr("audit.reflex.resume_all").arg(actor);
        if (action == QLatin1String("reflex.post")) return tr("audit.reflex.post").arg(actor, reflex, target(entry));
        if (action == QLatin1String("reflex.press")) return tr("audit.reflex.press").arg(actor, clean(d["button"].toString()), reflex);
        if (action == QLatin1String("reflex.restore")) return tr("audit.reflex.restore").arg(actor, reflex);
        if (action == QLatin1String("reflex.value_create") || action == QLatin1String("reflex.value_update")
            || action == QLatin1String("reflex.value_delete") || action == QLatin1String("reflex.value_set")) {
            const QString key = QStringLiteral("audit.") + action;
            return tr(key.toLatin1().constData()).arg(actor, clean(d["value"].toString()));
        }
        static const QStringList known = { "reflex.create", "reflex.update", "reflex.delete", "reflex.enable", "reflex.disable",
                                           "reflex.paused", "reflex.stop_run", "reflex.run_again", "reflex.run_now" };
        if (known.contains(action)) {
            const QString key = QStringLiteral("audit.") + action;
            return tr(key.toLatin1().constData()).arg(actor, reflex);
        }
    }

    // The server's emoji and stickers, by name and by kind.
    if (action.startsWith(QLatin1String("expression."))) {
        const bool sticker = d["kind"].toString() == QLatin1String("sticker");
        if (action == QLatin1String("expression.rename"))
            return tr(sticker ? "audit.expression.rename.sticker" : "audit.expression.rename.emoji")
                .arg(actor, clean(d["from"].toString()), clean(d["to"].toString()));
        if (action == QLatin1String("expression.add"))
            return tr(sticker ? "audit.expression.add.sticker" : "audit.expression.add.emoji").arg(actor, clean(d["name"].toString()));
        if (action == QLatin1String("expression.delete"))
            return tr(sticker ? "audit.expression.delete.sticker" : "audit.expression.delete.emoji").arg(actor, clean(d["name"].toString()));
    }

    // An answer marked, or no longer marked, on someone else's forum post.
    if (action == QLatin1String("message.forum_solve"))
        return tr(d["solved"].toBool() ? "audit.message.forum_solve.on" : "audit.message.forum_solve.off").arg(actor, target(entry));

    static const QStringList known = {
        "member.register", "member.kick", "member.ban", "member.unban", "member.delete", "member.self_delete",
        "member.recover",
        "member.owner", "member.force_password", "member.timeout", "member.timeout_end",
        "role.create", "role.update", "role.delete", "role.reorder",
        "category.create", "category.rename", "category.delete",
        "channel.create", "channel.rename", "channel.delete", "channel.default", "channel.move", "channel.reorder",
        "channel.rules", "channel.forum", "channel.list", "channel.slowmode", "channel.lock", "channel.unlock",
        "thread.rename", "thread.delete",
        "overwrite.set", "overwrite.clear", "overwrite.sync", "overwrite.detach",
        "invite.create", "invite.revoke", "invite.pause", "invite.resume",
        "message.delete", "message.bulk_delete", "message.bulk_move", "message.pin", "message.unpin", "message.card_close",
        "message.page_delete", "message.item_delete", "message.reaction_clear", "message.forum_tags", "message.item_edit",
        "event.edit", "event.delete", "event.poll_close", "event.poll_replace",
        "settings.update", "settings.template_import",
    };
    if (!known.contains(action)) return tr("audit.unknown").arg(actor, clean(action));

    const QString key = QStringLiteral("audit.") + action;
    const QString text = tr(key.toLatin1().constData());

    // Every name goes in at once, so one that looks like %2 stays as it is.
    if (text.contains(QLatin1String("%2"))) return text.arg(actor, target(entry));
    if (text.contains(QLatin1String("%1"))) return text.arg(actor);
    return text;
}

QStringList AuditLogSection::detailLines(const QJsonObject& entry) {
    const QString action = entry["action"].toString();
    const QJsonObject d = entry["details"].toObject();
    QStringList lines;
    if (d.isEmpty()) return lines;

    if (action == QLatin1String("category.rename") || action == QLatin1String("channel.rename")
        || action == QLatin1String("thread.rename")) {
        if (d.contains("from") && d.contains("to"))
            lines << tr("audit.detail.renamed").arg(clean(d["from"].toString()), clean(d["to"].toString()));
    } else if (action == QLatin1String("channel.create")) {
        if (d.contains("inCategory")) lines << tr("audit.detail.category").arg(bare(d["inCategory"].toObject(), true));

        // Its kind, where it is not the plain text channel every entry before kinds was.
        const QString type = d["type"].toString();
        if (type == QLatin1String("voice"))          lines << tr("audit.detail.channelType").arg(tr("audit.type.voice"));
        else if (type == QLatin1String("streaming")) lines << tr("audit.detail.channelType").arg(tr("audit.type.streaming"));
        else if (type == QLatin1String("announcements")) lines << tr("audit.detail.channelType").arg(tr("audit.type.announcements"));
        else if (type == QLatin1String("rules"))     lines << tr("audit.detail.channelType").arg(tr("audit.type.rules"));
        else if (type == QLatin1String("forum"))     lines << tr("audit.detail.channelType").arg(tr("audit.type.forum"));
        else if (type == QLatin1String("docs"))      lines << tr("audit.detail.channelType").arg(tr("audit.type.docs"));
        else if (type == QLatin1String("list"))      lines << tr("audit.detail.channelType").arg(tr("audit.type.list"));
        else if (type == QLatin1String("media"))     lines << tr("audit.detail.channelType").arg(tr("audit.type.media"));
        else if (type == QLatin1String("calendar"))  lines << tr("audit.detail.channelType").arg(tr("audit.type.calendar"));
        else if (type == QLatin1String("scheduling")) lines << tr("audit.detail.channelType").arg(tr("audit.type.scheduling"));
        else if (!type.isEmpty() && type != QLatin1String("text")) lines << tr("audit.detail.channelType").arg(clean(type));
    } else if (action == QLatin1String("channel.forum")) {
        lines << tr("audit.detail.forumTags").arg(d["tags"].toInt());
    } else if (action == QLatin1String("channel.list")) {
        lines << tr("audit.detail.listShape").arg(d["columns"].toInt()).arg(d["labels"].toInt());
    } else if (action == QLatin1String("message.page_delete")) {
        if (d["pages"].toInt() > 1) lines << tr("audit.detail.pagesWithIt").arg(d["pages"].toInt() - 1);
    } else if (action == QLatin1String("channel.rules")) {
        if (d["version"].toInt() > 0) lines << tr("audit.detail.rulesVersion").arg(d["version"].toInt());
        if (d["reagree"].toBool()) lines << tr("audit.detail.rulesAskedAgain");
    } else if (action == QLatin1String("thread.delete")) {
        if (d.contains("thread")) lines << tr("audit.detail.thread").arg(clean(d["thread"].toString()));
        if (d["messages"].toInt() > 0) lines << tr("audit.detail.messages").arg(d["messages"].toInt());
    } else if (action == QLatin1String("category.delete")) {
        if (d["channels"].toInt() > 0) lines << tr("audit.detail.channelsWithIt").arg(d["channels"].toInt());
    } else if (action == QLatin1String("channel.move")) {
        lines << tr("audit.detail.from").arg(bare(d["fromCategory"].toObject(), true));
        lines << tr("audit.detail.to").arg(bare(d["toCategory"].toObject(), true));

        // Whether it follows where it went, or kept what applied to it as its own.
        const QString permissions = d["permissions"].toString();
        if (permissions == QLatin1String("synced")) lines << tr("audit.detail.movedSynced");
        else if (permissions == QLatin1String("kept")) lines << tr("audit.detail.movedKept");
    } else if (action == QLatin1String("overwrite.sync") || action == QLatin1String("overwrite.detach")) {
        // The category it follows again, or whose set it took a copy of.
        if (d.contains("inCategory")) lines << tr("audit.detail.category").arg(bare(d["inCategory"].toObject(), true));
    } else if (action == QLatin1String("overwrite.set") || action == QLatin1String("overwrite.clear")) {
        // A role, or a single member: by the name they have now, or as the account that is gone.
        if (d.contains("role")) lines << tr("audit.detail.role").arg(roleName(d["role"].toObject()));
        else if (d["member"].isObject()) lines << tr("audit.detail.member").arg(who(d["member"].toObject(), true));
        if (d["detached"].toBool()) lines << tr("audit.detail.detached");

        const quint64 wasAllow = bits(d["allowBefore"]), wasDeny = bits(d["denyBefore"]);
        if (action == QLatin1String("overwrite.set")) {
            const quint64 allow = bits(d["allow"]), deny = bits(d["deny"]);
            addPermissions(lines, "audit.detail.nowAllowed", allow & ~wasAllow);
            addPermissions(lines, "audit.detail.nowDenied", deny & ~wasDeny);
            addPermissions(lines, "audit.detail.noLongerAllowed", wasAllow & ~allow);
            addPermissions(lines, "audit.detail.noLongerDenied", wasDeny & ~deny);
        } else {
            addPermissions(lines, "audit.detail.hadAllowed", wasAllow);
            addPermissions(lines, "audit.detail.hadDenied", wasDeny);
        }
    } else if (action == QLatin1String("role.create")) {
        const quint64 granted = bits(d["permissions"]);
        if (d["divider"].toBool()) lines << tr("audit.detail.aDivider");
        else if (granted) addPermissions(lines, "audit.detail.permissions", granted);
        else lines << tr("audit.detail.noPermissions");
    } else if (action == QLatin1String("role.update")) {
        const QJsonObject name = d["name"].toObject();
        if (!name.isEmpty()) lines << tr("audit.detail.renamed").arg(clean(name["from"].toString()), clean(name["to"].toString()));
        if (d["divider"].toBool()) lines << tr("audit.detail.nowDivider").arg(d["holders"].toInt());
        const QJsonObject perms = d["permissions"].toObject();
        addPermissions(lines, "audit.detail.permissionsGiven", bits(perms["added"]));
        addPermissions(lines, "audit.detail.permissionsTaken", bits(perms["removed"]));
        if (d.contains("color")) lines << tr("audit.detail.colorChanged");
        if (d.contains("hoist")) lines << tr(d["hoist"].toBool() ? "audit.detail.nowHoisted" : "audit.detail.noLongerHoisted");
        if (d.contains("mentionable"))
            lines << tr(d["mentionable"].toBool() ? "audit.detail.nowMentionable" : "audit.detail.noLongerMentionable");
    } else if (action == QLatin1String("member.recover")) {
        const QString by = d["by"].toString();
        if (by == QLatin1String("seed")) lines << tr("audit.detail.bySeed");
        else if (by == QLatin1String("backupCode")) lines << tr("audit.detail.byBackupCode");
    } else if (action == QLatin1String("invite.create")) {
        if (d["hours"].toInt() > 0) lines << tr("audit.detail.validFor").arg(d["hours"].toInt());
    } else if (action == QLatin1String("member.timeout")) {
        lines << tr("audit.detail.until").arg(moment(d["until"]));
        if (!d["reason"].toString().isEmpty()) lines << tr("audit.detail.reason").arg(clean(d["reason"].toString()));
    } else if (action == QLatin1String("channel.slowmode")) {
        lines << tr("audit.detail.slowMode").arg(slowLength(d["from"].toInt()), slowLength(d["to"].toInt()));
    } else if (action == QLatin1String("channel.lock")) {
        lines << (d["minutes"].toInt() == 0 ? tr("audit.detail.untilLifted") : tr("audit.detail.until").arg(moment(d["until"])));

        // The roles it was left open to, by the names they had then.
        QStringList open;
        for (const QJsonValue& v : d["exempt"].toArray()) open << roleName(v.toObject());
        if (!open.isEmpty()) lines << tr("audit.detail.stillOpenTo").arg(open.join(QStringLiteral(", ")));
    } else if (action == QLatin1String("invite.pause")) {
        lines << (d["minutes"].toInt() == 0 ? tr("audit.detail.untilResumed") : tr("audit.detail.until").arg(moment(d["until"])));
    } else if (action == QLatin1String("message.delete")) {
        if (d.contains("inChannel")) lines << tr("audit.detail.channel").arg(bare(d["inChannel"].toObject(), false));
    } else if (action == QLatin1String("message.reaction_clear")) {
        // Which reaction: an emoji as itself; one of the server's own as just that.
        const QString key = d["key"].toString();
        if (synapsys::model::expressions::customReactionId(key) != 0)
            lines << tr("audit.detail.reaction").arg(tr("audit.detail.serverEmoji"));
        else if (synapsys::model::expressions::isEmojiReaction(key))
            lines << tr("audit.detail.reaction").arg(clean(key));
    } else if (action == QLatin1String("message.bulk_delete")) {
        lines << tr("audit.detail.channel").arg(bare(entry["target"].toObject(), false));
        if (d["count"].toInt() > 0) lines << tr("audit.detail.messages").arg(d["count"].toInt());
    } else if (action == QLatin1String("settings.update")) {
        const QString name = d["name"].toString();
        const QString shown = name == QLatin1String("maxPinsPerChannel") ? tr("audit.detail.settingMaxPins")
                            : name == QLatin1String("maxEmoji") ? tr("audit.detail.settingMaxEmoji")
                            : name == QLatin1String("maxAnimatedEmoji") ? tr("audit.detail.settingMaxAnimatedEmoji")
                            : name == QLatin1String("maxStickers") ? tr("audit.detail.settingMaxStickers")
                            : clean(name);
        lines << tr("audit.detail.settingChanged").arg(shown, QString::number(d["from"].toInt()), QString::number(d["to"].toInt()));
    } else if (action == QLatin1String("settings.template_import")) {
        if (!d["template"].toString().isEmpty()) lines << tr("audit.detail.templateName").arg(clean(d["template"].toString()));
        lines << tr("audit.detail.templateAdded").arg(d["roles"].toInt()).arg(d["categories"].toInt()).arg(d["channels"].toInt());
        if (d["replaced"].toInt() > 0) lines << tr("audit.detail.templateReplaced").arg(d["replaced"].toInt());
        if (d["everyone"].toBool()) lines << tr("audit.detail.templateEveryone");
    } else if (action == QLatin1String("message.bulk_move")) {
        lines << tr("audit.detail.from").arg(bare(entry["target"].toObject(), false));
        lines << tr("audit.detail.to").arg(bare(d["toChannel"].toObject(), false));
        if (d["count"].toInt() > 0) lines << tr("audit.detail.messages").arg(d["count"].toInt());
    } else if (action == QLatin1String("reflex.create") || action == QLatin1String("reflex.update")) {
        lines << tr(d["enabled"].toBool() ? "audit.detail.reflexOn" : "audit.detail.reflexOff");
    } else if (action == QLatin1String("reflex.paused")) {
        // Why, as the list said it; an unknown reason by its code.
        static const QStringList reasons = { "RATE", "FAILING", "SAVER_LEFT", "SAVER_BANNED", "SAVER_LOST", "CHANNEL_GONE", "ROLE_GONE" };
        const QString reason = d["reason"].toString();
        if (reasons.contains(reason)) {
            const QString key = QStringLiteral("audit.detail.reflexReason.") + reason;
            lines << tr(key.toLatin1().constData());
        } else if (!reason.isEmpty()) {
            lines << clean(reason);
        }
        if (d.contains("until")) lines << tr("audit.detail.until").arg(moment(d["until"]));
    }

    // Whatever a reflex did is under its saver, with the reflex named.
    if (!action.startsWith(QLatin1String("reflex.")) && d["reflex"].isObject())
        lines << tr("audit.detail.byReflex").arg(clean(d["reflex"].toObject()["name"].toString()));
    return lines;
}
