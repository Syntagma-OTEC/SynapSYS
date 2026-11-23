#include "AuditLogSection.h"
#include "PermissionNames.h"

#include "src/model/Role.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/FlowLayout/FlowRow.h"
#include "src/ui/components/models/AdminUserModel.h"
#include "src/ui/pages/SettingsCard.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/model/Expressions.h"
#include "src/content/TextSanitize.h"

#include <QRegularExpression>
#include <QAbstractItemModel>
#include <QComboBox>
#include <QCollator>
#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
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

    /** @brief Room inside the card, left and right, as the kit's rows have. */
    constexpr int kCardSide = 16;

    /** @brief Between the time, who and what columns. */
    constexpr int kColumnGap = 12;

    /** @brief Under this width of the section, each entry's time and who go over what happened. */
    constexpr int kNarrowBelow = 520;

    /** @brief How many average characters of a name the who column holds before it cuts the rest. */
    constexpr int kByChars = 16;

    /** @brief The empty state's icon, in logical pixels. */
    constexpr int kEmptyIcon = 28;

    /**
     * @brief Marks a widget of the card as one of its blocks: it shows the card, under a line or not.
     * @param widget The widget.
     * @param ruled Whether a thin line goes over it.
     * @param strong Whether the line is the stronger one, as over a day or the foot.
     */
    void cardBlock(QWidget* widget, bool ruled, bool strong = false) {
        widget->setProperty("settingsBlock", true);
        widget->setProperty("ruled", ruled);
        if (strong) widget->setProperty("first", true);
        widget->setAttribute(Qt::WA_StyledBackground, true);
    }

    /**
     * @brief A muted label of the card, as a time or a heading.
     * @param parent Parent widget.
     * @param heavy Whether its words are set heavier, as a heading's.
     * @param capitals Whether its words are in capitals, as a column's heading.
     */
    QLabel* mutedLabel(QWidget* parent, bool heavy = false, bool capitals = false) {
        auto* label = synapsys::ui::plainLabel(new QLabel(parent));
        label->setObjectName("settingsRowHint");
        if (heavy || capitals) {
            QFont font = label->font();
            if (heavy) font.setWeight(QFont::DemiBold);
            if (capitals) font.setCapitalization(QFont::AllUppercase);
            label->setFont(font);
        }
        return label;
    }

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
    v->setSpacing(0);

    auto* column = new synapsys::ui::SettingsColumn(this);
    auto* card = new synapsys::ui::SettingsCard(column);
    column->addCard(card);
    v->addWidget(column);

    // The filters: what kind of action, and who did it; each with its name, on as many lines as the width needs.
    // Refresh stays at the right end.
    auto* filters = new FlowRow(card, 8);
    filters->setObjectName("auditFilters");

    groupLabel_ = new QLabel(filters);
    groupLabel_->setObjectName("settingsFieldName");
    group_ = new QComboBox(filters);
    group_->setObjectName("auditGroup");

    actorLabel_ = new QLabel(filters);
    actorLabel_->setObjectName("settingsFieldName");
    actor_ = new QComboBox(filters);
    actor_->setObjectName("auditActor");
    actor_->setMinimumContentsLength(14);
    actor_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);

    const auto pair = [filters](QLabel* label, QComboBox* box) {
        auto* together = new QWidget(filters);
        together->setObjectName("auditFilter");
        auto* row = new QHBoxLayout(together);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        label->setParent(together);
        box->setParent(together);
        label->setBuddy(box);
        row->addWidget(label);
        row->addWidget(box);
        filters->addWidget(together);
    };
    pair(groupLabel_, group_);
    pair(actorLabel_, actor_);

    refresh_ = synapsys::ui::settingsButton("secondary", card);
    refresh_->setObjectName("auditRefresh");

    auto* filterRow = new QHBoxLayout;
    filterRow->setSpacing(16);
    filterRow->addWidget(filters, 1);
    filterRow->addWidget(refresh_, 0, Qt::AlignTop);
    card->addBlock(filterRow, false);

    // The columns' headings, muted, in capitals.
    auto* head = new QHBoxLayout;
    head->setSpacing(kColumnGap);
    timeHead_ = mutedLabel(card, true, true);
    byHead_ = mutedLabel(card, true, true);
    whatHead_ = mutedLabel(card, true, true);
    head->addWidget(timeHead_);
    head->addWidget(byHead_);
    head->addWidget(whatHead_, 1);
    // Under the stronger line, as the first thing under the filters.
    header_ = card->addBlock(head);
    head->setContentsMargins(kCardSide, 6, kCardSide, 6);
    header_->setProperty("first", true);
    header_->hide();

    // Nothing to show, or loading: an icon over one line, in the middle of the card.
    empty_ = new QWidget(card);
    cardBlock(empty_, true, true);
    auto* emptyLayout = new QVBoxLayout(empty_);
    emptyLayout->setContentsMargins(kCardSide, 24, kCardSide, 24);
    emptyLayout->setSpacing(8);
    emptyIcon_ = new QLabel(empty_);
    emptyIcon_->setAlignment(Qt::AlignCenter);
    emptyIcon_->hide();
    status_ = new QLabel(empty_);
    status_->setObjectName("memberNote");
    status_->setAlignment(Qt::AlignCenter);
    status_->setWordWrap(true);
    emptyLayout->addWidget(emptyIcon_);
    emptyLayout->addWidget(status_);
    card->addBlock(empty_, true);

    // The day headings and entries, each under its own line.
    auto* list = new QWidget(card);
    cardBlock(list, false);
    rows_ = new QVBoxLayout(list);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(0);
    card->addBlock(list, false);

    // Load more, in the middle of the card's foot.
    more_ = synapsys::ui::settingsButton("secondary", card);
    more_->setObjectName("auditMore");
    auto* foot = new QHBoxLayout;
    foot->addStretch(1);
    foot->addWidget(more_);
    foot->addStretch(1);
    foot_ = card->addBlock(foot);
    foot->setContentsMargins(kCardSide, 10, kCardSide, 10);
    foot_->setProperty("first", true);
    foot_->hide();

    for (const char* group : { "", "members", "roles", "picks", "channels", "invites", "messages", "settings", "expressions", "reflexes" })
        group_->addItem(QString(), QString::fromLatin1(group));

    retranslate();
    fillActors();
    measureColumns();

    connect(group_, &QComboBox::currentIndexChanged, this, &AuditLogSection::reload);
    connect(actor_, &QComboBox::currentIndexChanged, this, &AuditLogSection::reload);
    connect(refresh_, &QPushButton::clicked, this, &AuditLogSection::reload);
    connect(more_, &QPushButton::clicked, this, &AuditLogSection::loadMore);

    // A new date or time style, or midnight moving Today on: every row says it again.
    connect(&DateTimeFormat::instance(), &DateTimeFormat::changed, this, [this] {
        measureColumns();
        rebuildRows();
    });

    // Members joining, leaving or renamed: the list of who did it is filled
    // again once for all of a burst, and only while this section is on
    // screen, else when it next is. A presence change, a new picture or a role
    // changes nothing in it.
    if (members_) {
        auto* refill = new QTimer(this);
        refill->setSingleShot(true);
        refill->setInterval(0);
        connect(refill, &QTimer::timeout, this, &AuditLogSection::fillActors);
        const auto later = [this, refill] {
            actorsStale_ = true;
            if (isVisible()) refill->start();
        };
        connect(members_, &QAbstractItemModel::modelReset, refill, later);
        connect(members_, &QAbstractItemModel::rowsInserted, refill, later);
        connect(members_, &QAbstractItemModel::rowsRemoved, refill, later);
        connect(members_, &QAbstractItemModel::dataChanged, refill,
                [this, later](const QModelIndex& first, const QModelIndex& last) {
            // Only a member whose shown name is not the one in the filter.
            for (int r = first.row(); r <= last.row(); ++r) {
                const QModelIndex i = members_->index(r, 0);
                const qint64 id = i.data(AdminUserModel::UserIdRole).toLongLong();
                if (clean(i.data(Qt::DisplayRole).toString()) != actorNames_.value(id)) {
                    later();
                    return;
                }
            }
        });
    }
}

void AuditLogSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (actorsStale_) fillActors();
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
        foot_->setVisible(false);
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
    foot_->setVisible(hasMore_);
    more_->setEnabled(true);
    updateStatus();
}

void AuditLogSection::rebuildRows() {
    while (rows_->count() > 0) {
        QLayoutItem* item = rows_->takeAt(0);
        if (QWidget* w = item->widget()) delete w;
        delete item;
    }
    shown_.clear();
    lastDay_ = QDate();

    for (const QJsonObject& e : entries_) addRow(e);
}

void AuditLogSection::addDay(const QDate& day) {
    auto* heading = new QWidget(this);
    cardBlock(heading, true, true);
    auto* layout = new QHBoxLayout(heading);
    layout->setContentsMargins(kCardSide, 10, kCardSide, 4);

    auto* label = mutedLabel(heading, true);
    label->setText(DateTimeFormat::instance().daySeparator(day));
    layout->addWidget(label);
    rows_->addWidget(heading);
}

void AuditLogSection::addRow(const QJsonObject& entry) {
    const QDateTime at = QDateTime::fromString(entry["at"].toString(), Qt::ISODateWithMs).toLocalTime();
    if (at.isValid() && at.date() != lastDay_) {
        lastDay_ = at.date();
        addDay(lastDay_);
    }

    auto* row = new QWidget(this);
    cardBlock(row, true);
    auto* layout = new QBoxLayout(QBoxLayout::LeftToRight, row);
    layout->setContentsMargins(kCardSide, 8, kCardSide, 8);

    // Plain text, every one: the names in them are whatever people typed.
    // The time and who did it, at the top of the row.
    auto* meta = new QHBoxLayout;
    meta->setSpacing(kColumnGap);
    meta->setAlignment(Qt::AlignTop);

    auto* when = mutedLabel(row);
    when->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    if (at.isValid()) when->setText(DateTimeFormat::instance().formatTime(at.time()));

    // The console in the danger colour, as what the server itself did.
    const QJsonObject actor = entry["actor"].toObject();
    const QString name = actor["console"].toBool() ? tr("label.auditConsole") : who(actor, true);
    // A name is someone's own words: shown as they are, never as markup.
    auto* by = new ElidedLabel(row);
    by->setTextFormat(Qt::PlainText);
    by->setObjectName("auditBy");
    by->setProperty("console", actor["console"].toBool());
    by->setFullText(name);
    by->setToolTip(synapsys::ui::plainToolTip(name));

    meta->addWidget(when);
    meta->addWidget(by, 1);
    layout->addLayout(meta);

    // What happened, and what changed under it.
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    auto* what = synapsys::ui::plainLabel(new QLabel(row));
    what->setObjectName("auditSummary");
    what->setWordWrap(true);
    what->setText(summary(entry));
    words->addWidget(what);

    const QStringList lines = detailLines(entry);
    if (!lines.isEmpty()) {
        auto* details = mutedLabel(row);
        details->setWordWrap(true);
        details->setText(lines.join(QLatin1Char('\n')));
        words->addWidget(details);
    }
    layout->addLayout(words, 1);

    rows_->addWidget(row);
    shown_.append({ layout, when, by, what });
    shapeRow(shown_.last());
}

void AuditLogSection::measureColumns() {
    // The time as wide as the widest a time is written, the heading's word included.
    timeHead_->ensurePolished();
    QFont plain = timeHead_->font();
    plain.setWeight(QFont::Normal);
    plain.setCapitalization(QFont::MixedCase);
    const QFontMetrics times(plain);
    const DateTimeFormat& format = DateTimeFormat::instance();
    timeWidth_ = std::max({ times.horizontalAdvance(format.formatTime(QTime(12, 58))),
                            times.horizontalAdvance(format.formatTime(QTime(22, 58))),
                            timeHead_->sizeHint().width() }) + 2;

    // Who: room for a name of a fair length; a longer one is cut, and whole in its tooltip.
    byWidth_ = std::max(fontMetrics().averageCharWidth() * kByChars, byHead_->sizeHint().width());

    timeHead_->setFixedWidth(timeWidth_);
    byHead_->setFixedWidth(byWidth_);
    for (const EntryRow& row : std::as_const(shown_)) shapeRow(row);
}

void AuditLogSection::shapeRow(const EntryRow& row) {
    row.layout->setDirection(narrow_ ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    row.layout->setSpacing(narrow_ ? 2 : kColumnGap);
    row.time->setFixedWidth(timeWidth_);

    // In columns, who is as wide as its column and both sit on the first line of what happened.
    if (narrow_) {
        row.by->setMinimumWidth(0);
        row.by->setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        row.by->setFixedWidth(byWidth_);
    }
    row.what->ensurePolished();
    const int line = narrow_ ? 0 : row.what->fontMetrics().height();
    row.time->setMinimumHeight(line);
    row.by->setMinimumHeight(line);
}

void AuditLogSection::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);

    const bool narrow = width() < kNarrowBelow;
    if (narrow == narrow_) return;
    narrow_ = narrow;
    for (const EntryRow& row : std::as_const(shown_)) shapeRow(row);
    header_->setVisible(!entries_.isEmpty() && !narrow_);
}

void AuditLogSection::updateStatus() {
    QString text;
    const char16_t* icon = nullptr;
    if (!pending_.isEmpty() && !pendingAppends_) {
        text = tr("label.auditLoading");
    } else if (failed_) {
        text = tr("label.auditLoadFailed");
        icon = u"error";
    } else if (entries_.isEmpty()) {
        text = group_->currentIndex() > 0 || actor_->currentIndex() > 0 ? tr("label.auditNothingMatches")
                                                                         : tr("label.auditNothingYet");
        icon = u"history";
    }

    // Painted now, in the theme of now; a new look paints it again.
    emptyIcon_->setPixmap(icon ? synapsys::ui::themedIcon(icon).pixmap(QSize(kEmptyIcon, kEmptyIcon), devicePixelRatioF())
                               : QPixmap());
    emptyIcon_->setVisible(icon != nullptr);
    status_->setText(text);
    empty_->setVisible(!text.isEmpty());
    header_->setVisible(!entries_.isEmpty() && !narrow_);
}

void AuditLogSection::fillActors() {
    actorsStale_ = false;
    actorNames_.clear();

    const QString chosen = actor_->currentData().toString();

    // Sorted for the user's language, by a key made once per name rather than a comparison of two each time.
    struct Person { QCollatorSortKey key; QString name; QString id; };
    QList<Person> people;
    const QCollator collator;

    if (members_) {
        const int rows = members_->rowCount();
        people.reserve(rows);
        actorNames_.reserve(rows);
        for (int r = 0; r < rows; ++r) {
            const QModelIndex i = members_->index(r, 0);
            const qint64 userId = i.data(AdminUserModel::UserIdRole).toLongLong();
            const QString name = clean(i.data(Qt::DisplayRole).toString());
            actorNames_.insert(userId, name);
            if (!name.isEmpty() && userId != 0) people.append({ collator.sortKey(name), name, QString::number(userId) });
        }
    }
    std::sort(people.begin(), people.end(), [](const Person& a, const Person& b) { return a.key.compare(b.key) < 0; });

    // Rebuilt without asking for the log again: the choice stays what it was.
    const QSignalBlocker block(actor_);
    actor_->clear();
    actor_->addItem(tr("label.auditAnyone"), QString());
    actor_->addItem(tr("label.auditConsole"), kConsoleId);
    for (const Person& person : std::as_const(people)) actor_->addItem(person.name, person.id);
    const int index = actor_->findData(chosen);
    actor_->setCurrentIndex(index >= 0 ? index : 0);
}

void AuditLogSection::retranslate() {
    groupLabel_->setText(tr("label.auditFilterAction"));
    actorLabel_->setText(tr("label.auditFilterActor"));
    refresh_->setText(tr("button.auditRefresh"));
    more_->setText(tr("button.auditLoadMore"));
    timeHead_->setText(tr("label.auditColumnTime"));
    byHead_->setText(tr("label.auditColumnBy"));
    whatHead_->setText(tr("label.auditColumnWhat"));

    const char* groups[] = { "label.auditAllActions", "label.auditGroupMembers", "label.auditGroupRoles", "label.auditGroupPicks",
                             "label.auditGroupChannels", "label.auditGroupInvites", "label.auditGroupMessages",
                             "label.auditGroupSettings", "label.auditGroupExpressions", "label.auditGroupReflexes" };
    for (int i = 0; i < group_->count() && i < 10; ++i) group_->setItemText(i, tr(groups[i]));

    if (actor_->count() >= 2) {
        actor_->setItemText(0, tr("label.auditAnyone"));
        actor_->setItemText(1, tr("label.auditConsole"));
    }
    updateStatus();
}

void AuditLogSection::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        retranslate();
        measureColumns();
        rebuildRows();
    } else if (event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange) {
        // Other sizes of type: the columns fit their words again, and the icon takes the theme's colour.
        measureColumns();
        updateStatus();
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

    // A member's own pick in a Roles channel: they are the one who did it, and the one it was done to.
    if (action == QLatin1String("pick.add") || action == QLatin1String("pick.drop")) {
        const QString key = QStringLiteral("audit.") + action;
        return tr(key.toLatin1().constData()).arg(actor, roleName(d["role"].toObject()));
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

    // A forum post locked or unlocked, closed as a duplicate or reopened, merged into another.
    if (action == QLatin1String("message.forum_lock"))
        return tr(d["locked"].toBool() ? "audit.message.forum_lock.on" : "audit.message.forum_lock.off").arg(actor, target(entry));
    if (action == QLatin1String("message.forum_duplicate"))
        return tr(d["duplicate"].toBool() ? "audit.message.forum_duplicate.on" : "audit.message.forum_duplicate.off").arg(actor, target(entry));
    if (action == QLatin1String("message.forum_merge"))
        return tr("audit.message.forum_merge").arg(actor, target(entry), QString::number(d["count"].toInt()));

    static const QStringList known = {
        "member.register", "member.kick", "member.ban", "member.unban", "member.delete", "member.self_delete",
        "member.recover", "device.list", "device.reset", "device.removed",
        "member.owner", "member.force_password", "member.timeout", "member.timeout_end",
        "member.call_mute", "member.call_unmute", "member.call_deafen", "member.call_undeafen", "member.call_disconnect",
        "member.call_stop_stream",
        "member.call_move", "member.call_stage_up", "member.call_stage_down", "member.call_lower_hand",
        "role.create", "role.update", "role.delete", "role.reorder",
        "category.create", "category.rename", "category.delete",
        "channel.create", "channel.rename", "channel.delete", "channel.default", "channel.move", "channel.reorder",
        "channel.rules", "channel.forum", "channel.list", "channel.list_template_apply", "channel.list_template_save",
        "channel.list_template_delete", "channel.slowmode", "channel.lock", "channel.unlock", "channel.takeover",
        "channel.roles_page", "channel.voice_settings", "channel.room_create", "channel.room_update", "channel.room_delete",
        "thread.rename", "thread.delete", "thread.lock", "thread.unlock", "thread.archive", "thread.unarchive", "thread.to_forum",
        "thread.audience",
        "overwrite.set", "overwrite.clear", "overwrite.sync", "overwrite.detach",
        "invite.create", "invite.revoke", "invite.pause", "invite.resume",
        "message.delete", "message.bulk_delete", "message.bulk_move", "message.pin", "message.unpin", "message.card_close",
        "message.page_delete", "message.page_access", "message.page_template", "message.page_template_delete",
        "message.page_comment_resolve", "message.page_comment_reopen", "message.page_comment_delete", "message.post_schedule_cancel",
        "message.item_delete", "message.reaction_clear", "message.forum_tags", "message.item_edit",
        "message.album_edit", "message.album_delete",
        "event.edit", "event.delete", "event.poll_close", "event.poll_replace",
        "settings.update", "settings.template_import", "settings.server_profile",
        "settings.integrity_mismatch", "settings.integrity_accept",
        "plexus.link_add", "plexus.link_remove", "plexus.link_pause", "plexus.link_resume", "plexus.link_auto_pause",
        "plexus.link_key_changed", "plexus.link_key_kept", "plexus.link_approve", "plexus.server_block", "plexus.server_unblock",
        "plexus.hub_new", "plexus.hub_invite", "plexus.hub_answer", "plexus.hub_withdraw", "plexus.hub_remove_server",
        "plexus.hub_close", "plexus.hub_may_join", "plexus.hub_channel",
        "plexus.hub_role", "plexus.hub_kick", "plexus.hub_ban", "plexus.hub_unban", "plexus.hub_remove",
        "plexus.hub_call_moderate",
        "plexus.hub_move_start", "plexus.hub_move_answer", "plexus.hub_move_done", "plexus.hub_move_failed",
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

    // A channel a reflex made, closed or locked, and why: a reflex's own doing says which.
    if (action.startsWith(QLatin1String("channel.")) && d.contains("reflex")) {
        const QString name = clean(d["reflex"].toObject()["name"].toString());
        if (!name.isEmpty()) lines << tr("audit.detail.byReflex").arg(name);
        if (d["reason"].toString() == QLatin1String("idle")) lines << tr("audit.detail.quiet");
    }

    // A Roles channel's page: how many groups and roles it has now, and how many came on and went off it.
    if (action == QLatin1String("channel.roles_page")) {
        lines << tr("audit.detail.rolesPage").arg(d["groups"].toInt()).arg(d["roles"].toInt());
        if (const auto added = d["added"].toArray().size(); added > 0) lines << tr("audit.detail.rolesPageAdded").arg(added);
        if (const auto removed = d["removed"].toArray().size(); removed > 0) lines << tr("audit.detail.rolesPageRemoved").arg(removed);
        return lines;
    }

    if (action == QLatin1String("category.rename") || action == QLatin1String("channel.rename")
        || action == QLatin1String("thread.rename")) {
        if (d.contains("from") && d.contains("to"))
            lines << tr("audit.detail.renamed").arg(clean(d["from"].toString()), clean(d["to"].toString()));
        if (d["private"].toBool()) lines << tr("audit.detail.privateThread");
    } else if (action == QLatin1String("channel.create")) {
        if (d.contains("inCategory")) lines << tr("audit.detail.category").arg(bare(d["inCategory"].toObject(), true));

        // Its kind, where it is not the plain text channel every entry before kinds was.
        const QString type = d["type"].toString();
        if (type == QLatin1String("voice"))          lines << tr("audit.detail.channelType").arg(tr("audit.type.voice"));
        else if (type == QLatin1String("streaming")) lines << tr("audit.detail.channelType").arg(tr("audit.type.streaming"));
        else if (type == QLatin1String("announcements")) lines << tr("audit.detail.channelType").arg(tr("audit.type.announcements"));
        else if (type == QLatin1String("rules"))     lines << tr("audit.detail.channelType").arg(tr("audit.type.rules"));
        else if (type == QLatin1String("roles"))     lines << tr("audit.detail.channelType").arg(tr("audit.type.roles"));
        else if (type == QLatin1String("forum"))     lines << tr("audit.detail.channelType").arg(tr("audit.type.forum"));
        else if (type == QLatin1String("docs"))      lines << tr("audit.detail.channelType").arg(tr("audit.type.docs"));
        else if (type == QLatin1String("list"))      lines << tr("audit.detail.channelType").arg(tr("audit.type.list"));
        else if (type == QLatin1String("media"))     lines << tr("audit.detail.channelType").arg(tr("audit.type.media"));
        else if (type == QLatin1String("calendar"))  lines << tr("audit.detail.channelType").arg(tr("audit.type.calendar"));
        else if (type == QLatin1String("scheduling")) lines << tr("audit.detail.channelType").arg(tr("audit.type.scheduling"));
        else if (!type.isEmpty() && type != QLatin1String("text")) lines << tr("audit.detail.channelType").arg(clean(type));
    } else if (action == QLatin1String("channel.forum")) {
        lines << tr("audit.detail.forumTags").arg(d["tags"].toInt());
        if (d.contains(QStringLiteral("qa"))) lines << (d["qa"].toBool() ? tr("audit.detail.forumQaOn") : tr("audit.detail.forumQaOff"));
    } else if (action == QLatin1String("channel.list")) {
        lines << tr("audit.detail.listShape").arg(d["columns"].toInt()).arg(d["labels"].toInt());
    } else if (action == QLatin1String("message.page_delete")) {
        if (d["pages"].toInt() > 1) lines << tr("audit.detail.pagesWithIt").arg(d["pages"].toInt() - 1);
    } else if (action == QLatin1String("channel.rules")) {
        if (d["version"].toInt() > 0) lines << tr("audit.detail.rulesVersion").arg(d["version"].toInt());
        if (d["reagree"].toBool()) lines << tr("audit.detail.rulesAskedAgain");
    } else if (action.startsWith(QLatin1String("thread.")) && action != QLatin1String("thread.delete")
               && action != QLatin1String("thread.rename")) {
        if (d.contains("thread")) lines << tr("audit.detail.thread").arg(clean(d["thread"].toString()));
        if (d["private"].toBool()) lines << tr("audit.detail.privateThread");
        if (d["added"].toInt() > 0) lines << tr("audit.detail.threadPeopleAdded").arg(d["added"].toInt());
        if (d["removed"].toInt() > 0) lines << tr("audit.detail.threadPeopleRemoved").arg(d["removed"].toInt());
        if (d.contains("forum")) lines << tr("audit.detail.intoForum").arg(clean(d["forum"].toString()));
        if (d.contains("reflex")) {
            const QString name = clean(d["reflex"].toObject()["name"].toString());
            if (!name.isEmpty()) lines << tr("audit.detail.byReflex").arg(name);
        }
    } else if (action == QLatin1String("thread.delete")) {
        if (d.contains("thread")) lines << tr("audit.detail.thread").arg(clean(d["thread"].toString()));
        if (d["private"].toBool()) lines << tr("audit.detail.privateThread");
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
        if (d["pickDropped"].toBool()) lines << tr("audit.detail.noLongerPickable");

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
        if (d.contains("selfAssignable"))
            lines << tr(d["selfAssignable"].toBool() ? "audit.detail.nowPickable" : "audit.detail.noLongerPickable");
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
    } else if (action == QLatin1String("message.delete") || action.startsWith(QLatin1String("member.call_"))) {
        if (d.contains("inChannel")) lines << tr("audit.detail.channel").arg(bare(d["inChannel"].toObject(), false));
        if (d.contains("room")) lines << tr("audit.detail.room").arg(clean(d["room"].toString()));
    } else if (action.startsWith(QLatin1String("channel.room_"))) {
        lines << tr("audit.detail.room").arg(clean(d["room"].toString()));
    } else if (action == QLatin1String("channel.voice_settings")) {
        lines << tr("audit.detail.voiceSettings").arg(d["bitrate"].toInt()).arg(d["maxRooms"].toInt()).arg(d["defaultLimit"].toInt());
        lines << (d["tempRooms"].toBool() ? tr("audit.detail.tempRoomsOn") : tr("audit.detail.tempRoomsOff"));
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
    } else if (action == QLatin1String("settings.server_profile")) {
        if (!d["to"].toString().isEmpty())
            lines << tr("audit.detail.serverRenamed").arg(clean(d["from"].toString()), clean(d["to"].toString()));
        if (d["motd"].toBool()) lines << tr("audit.detail.motdChanged");
        if (d["picture"].toString() == QLatin1String("set")) lines << tr("audit.detail.serverPictureSet");
        else if (d["picture"].toString() == QLatin1String("removed")) lines << tr("audit.detail.serverPictureRemoved");
    } else if (action == QLatin1String("settings.integrity_mismatch") || action == QLatin1String("settings.integrity_accept")) {
        if (!d["part"].toString().isEmpty()) lines << tr("audit.detail.integrityPart").arg(clean(d["part"].toString()));
    } else if (action.startsWith(QLatin1String("plexus."))) {
        // Which link, by this server's name for it, and the keys involved; a hub's actions name the hub (17g-5).
        if (action.startsWith(QLatin1String("plexus.hub_")) && !d["name"].toString().isEmpty())
            lines << tr("audit.detail.plexusHub").arg(clean(d["name"].toString()));
        // A hub's ranks and moderation (17g-6a): whom it was done to, by which hub staff member, and how. A move (17g-6d)
        // names servers instead: where to, where from, and who asked.
        const bool move = action.startsWith(QLatin1String("plexus.hub_move_"));
        if (move) {
            if (!d["target"].toString().isEmpty()) lines << tr("audit.detail.hubMoveTo").arg(clean(d["target"].toString()));
            if (!d["host"].toString().isEmpty()) lines << tr("audit.detail.hubMoveFrom").arg(clean(d["host"].toString()));
            if (d["by"].toString() == QLatin1String("owner")) lines << tr("audit.detail.hubMoveByOwner");
            else if (d["by"].toString() == QLatin1String("operator")) lines << tr("audit.detail.hubMoveByOperator");
        } else {
            if (!d["target"].toString().isEmpty()) lines << tr("audit.detail.hubMember").arg(clean(d["target"].toString()));
            if (!d["by"].toString().isEmpty()) lines << tr("audit.detail.hubBy").arg(clean(d["by"].toString()));
        }
        if (!d["author"].toString().isEmpty()) lines << tr("audit.detail.hubAuthor").arg(clean(d["author"].toString()));
        if (action == QLatin1String("plexus.hub_role") && !d["role"].toString().isEmpty())
            lines << tr("audit.detail.hubRole").arg(clean(d["role"].toString()), clean(d["was"].toString()));
        if (action == QLatin1String("plexus.hub_ban") && d["removePosts"].toBool()) lines << tr("audit.detail.hubBanPosts");
        // A hub call's moderation (17g-6c): what was done; a streaming channel's most streams at once.
        if (action == QLatin1String("plexus.hub_call_moderate")) {
            const QString what = d["action"].toString();
            if (what == QLatin1String("mute")) lines << tr("audit.detail.hubCallMute");
            else if (what == QLatin1String("unmute")) lines << tr("audit.detail.hubCallUnmute");
            else if (what == QLatin1String("disconnect")) lines << tr("audit.detail.hubCallDisconnect");
            else if (what == QLatin1String("stopstream")) lines << tr("audit.detail.hubCallStopStream");
        }
        if (action == QLatin1String("plexus.hub_channel") && d["maxStreams"].isDouble())
            lines << tr("audit.detail.hubMaxStreams").arg(std::clamp(d["maxStreams"].toInt(), 1, 16));
        // A hub's move (17g-6d): accepted or declined, and why one failed.
        if (action == QLatin1String("plexus.hub_move_answer") && d["accept"].isBool())
            lines << (d["accept"].toBool() ? tr("audit.detail.hubMoveAccepted") : tr("audit.detail.hubMoveDeclined"));
        if (action == QLatin1String("plexus.hub_move_failed") && !d["reason"].toString().isEmpty())
            lines << tr("audit.detail.hubMoveReason").arg(clean(d["reason"].toString()));
        if (!d["alias"].toString().isEmpty()) lines << tr("audit.detail.plexusLink").arg(clean(d["alias"].toString()));
        if (!d["from"].toString().isEmpty()) lines << tr("audit.detail.plexusFromFingerprint").arg(clean(d["from"].toString()));
        if (!d["fingerprint"].toString().isEmpty()) lines << tr("audit.detail.plexusFingerprint").arg(clean(d["fingerprint"].toString()));
        if (!d["presented"].toString().isEmpty()) lines << tr("audit.detail.plexusPresented").arg(clean(d["presented"].toString()));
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
