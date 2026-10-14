#include "ChannelsSection.h"
#include "ui_channelsSection.h"
#include "ChannelPermissionsPane.h"
#include "ChannelModerationEditor.h"
#include "src/ui/ModerationGlyphs.h"
#include "src/theme/ThemeColors.h"
#include "SubjectPicker.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/dialogs/CreateChannelDialog.h"
#include "src/ui/components/models/AdminUserModel.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/PlainText.h"
#include "src/session/ClientSession.h"
#include <QButtonGroup>
#include <QDateTime>
#include <QCoreApplication>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <utility>

using synapsys::model::Overwrite;

namespace {
    /** @brief Marks a category or channel whose set keeps @everyone out, for the lock in the tree. */
    constexpr int kPrivateRole = Qt::UserRole + 40;

    /** @return @everyone, as a subject. */
    Overwrite everyone() {
        Overwrite w;
        w.id = synapsys::model::kEveryoneRoleId;
        return w;
    }

    /** @return Whether a set keeps @everyone from seeing what it applies to. */
    bool isPrivateSet(const QVector<Overwrite>& set) {
        return (synapsys::model::entryFor(set, everyone()).deny & synapsys::model::ViewChannel) != 0;
    }

    /** @return Whether two sets say the same about everyone, in whatever order. */
    bool sameSet(const QVector<Overwrite>& a, const QVector<Overwrite>& b) {
        const auto covered = [](const QVector<Overwrite>& from, const QVector<Overwrite>& in) {
            return std::all_of(from.cbegin(), from.cend(), [&](const Overwrite& w) {
                const Overwrite other = synapsys::model::entryFor(in, w);
                return other.allow == w.allow && other.deny == w.deny;
            });
        };
        return covered(a, b) && covered(b, a);
    }

    /** @return The name the Create channel dialog gives a kind. */
    QString typeName(synapsys::model::ChannelType type) {
        const QString key = synapsys::model::channelTypeKey(type);
        const QByteArray source = "label.type" + key.left(1).toUpper().toLatin1() + key.mid(1).toLatin1();
        return QCoreApplication::translate("CreateChannelDialog", source.constData());
    }

    /** @return Whether a set says anything about a role or member. */
    bool names(const QVector<Overwrite>& set, const Overwrite& who) {
        return std::any_of(set.cbegin(), set.cend(), [&](const Overwrite& w) { return w.sameSubject(who); });
    }

    /**
     * @class SettingsTreeDelegate
     * @brief The channel tree's rows, with a small lock at the end of a private one.
     */
    class SettingsTreeDelegate : public ChannelItemDelegate {
    public:
        using ChannelItemDelegate::ChannelItemDelegate;

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            ChannelItemDelegate::paint(painter, option, index);

            // Slow mode and a lock, before the padlock of a private one.
            const bool priv = index.data(kPrivateRole).toBool();
            const bool slow = index.data(ChannelSlowModeRole).toBool();
            const bool locked = index.data(ChannelLockedRole).toBool();
            if (slow || locked) {
                QColor muted = option.palette.text().color();
                muted.setAlpha(150);
                const QColor danger = synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger"));
                const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
                synapsys::ui::paintModerationMarks(painter, option.rect.right() - 10 - (priv ? 18 : 0), option.rect.center().y(),
                                                   slow, locked, muted, danger.isValid() ? danger : muted, ratio);
            }
            if (!priv) return;

            // The wireframe's lock, on its 24-unit grid: a body, and the shackle over it.
            constexpr qreal kSize = 12;
            const QRectF box(option.rect.right() - 10 - kSize, option.rect.center().y() - kSize / 2 + 0.5, kSize, kSize);
            QPainterPath lock;
            lock.addRect(6, 11, 12, 9);
            lock.moveTo(8.5, 11);
            lock.lineTo(8.5, 8);
            lock.arcTo(QRectF(8.5, 4.5, 7, 7), 180, -180);
            lock.lineTo(15.5, 11);

            QTransform scale;
            scale.translate(box.left(), box.top());
            scale.scale(kSize / 24.0, kSize / 24.0);

            QColor ink = option.palette.text().color();
            ink.setAlpha(150);

            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(QPen(ink, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(scale.map(lock));
            painter->restore();
        }
    };
}

QBoxLayout* ChannelsSection::panes() const {
    return ui->body;
}

ChannelsSection::ChannelsSection(QStandardItemModel *sourceModelPtr, synapsys::session::ClientSession* session,
                                 AdminUserModel* members, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::ChannelsSection)
    , sourceModel(sourceModelPtr)
    , session_(session)
    , members_(members) {
    ui->setupUi(this);

    // Beside the tree, the selected item: its name and kind, then its two tabs.
    ui->itemPane->setObjectName(QStringLiteral("channelItemPane"));
    ui->itemPane->setAttribute(Qt::WA_StyledBackground, true);
    ui->emptyLabel->setObjectName(QStringLiteral("memberNote"));
    ui->emptyPage->setObjectName(QStringLiteral("channelItemPage"));
    ui->overviewPage->setObjectName(QStringLiteral("channelItemPage"));

    itemGlyph_ = new QLabel(ui->itemPane);
    itemGlyph_->setFixedSize(18, 18);
    // Cut short where the pane is narrow, rather than keeping it wide.
    itemTitle_ = new ElidedLabel(ui->itemPane);
    itemTitle_->setObjectName(QStringLiteral("channelItemTitle"));

    tabOverview_ = new QPushButton(tr("tab.overview"), ui->itemPane);
    tabPermissions_ = new QPushButton(tr("tab.permissions"), ui->itemPane);
    auto* tabs = new QButtonGroup(this);
    for (QPushButton* tab : { tabOverview_, tabPermissions_ }) {
        tab->setObjectName(QStringLiteral("channelItemTab"));
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        tabs->addButton(tab);
    }
    tabOverview_->setChecked(true);

    ui->itemHeader->addWidget(itemGlyph_, 0, Qt::AlignVCenter);
    ui->itemHeader->addWidget(itemTitle_, 1, Qt::AlignVCenter);
    ui->itemHeader->addSpacing(4);
    ui->itemHeader->addWidget(tabOverview_, 0, Qt::AlignVCenter);
    ui->itemHeader->addWidget(tabPermissions_, 0, Qt::AlignVCenter);

    connect(tabOverview_, &QPushButton::clicked, this, [this] { onPermissionsTab_ = false; refreshPane(); });
    connect(tabPermissions_, &QPushButton::clicked, this, [this] { onPermissionsTab_ = true; refreshPane(); });

    // The Overview: what the item is, and the buttons that were above the tree.
    overviewName_ = synapsys::ui::plainLabel(new QLabel(ui->overviewPage));
    overviewType_ = synapsys::ui::plainLabel(new QLabel(ui->overviewPage));
    ui->overviewForm->addRow(tr("label.itemName"), overviewName_);
    ui->overviewForm->addRow(tr("label.itemType"), overviewType_);

    // A channel's slow mode and lock, under what it is.
    moderation_ = new ChannelModerationEditor(session_, ui->overviewPage);
    moderation_->setNameLookup([this](quint64 userId) {
        const AdminUserEntry* entry = members_ ? members_->entryFor(static_cast<qint64>(userId)) : nullptr;
        if (!entry) return QString();
        return entry->displayName.isEmpty() ? entry->username : entry->displayName;
    });
    ui->overviewLayout->insertWidget(1, moderation_);
    connect(moderation_, &ChannelModerationEditor::saveRequested, this, [this](const QByteArray& payload) {
        moderationSaving_ = true;
        emit requestChannelUpdate(payload);
    });

    // The Permissions: the pane draws, this section decides and records.
    permissionsPane_ = new ChannelPermissionsPane(ui->itemPages);
    ui->itemPages->addWidget(permissionsPane_);
    picker_ = new SubjectPicker(this);

    connect(permissionsPane_, &ChannelPermissionsPane::entryChanged, this, [this](const Overwrite& entry) {
        QStandardItem* item = currentItem();
        if (!item) return;
        const bool saw = seesIt(item);
        if (!putEntry(item, entry)) return;
        permissionsChanged(item, saw);
    });

    connect(permissionsPane_, &ChannelPermissionsPane::syncRequested, this, [this] {
        QStandardItem* item = currentItem();
        if (!item || !item->parent()) return;
        const bool saw = seesIt(item);
        permissions_.channels[getItemIdString(item)] = ChannelSet{};
        permissionsChanged(item, saw);
    });

    connect(permissionsPane_, &ChannelPermissionsPane::privateToggled, this, [this](bool on, const QRect& anchor) {
        using namespace synapsys::model;
        QStandardItem* item = currentItem();
        if (!item) return;

        // Only @everyone's View Channel changes; whatever else it says stays.
        const bool saw = seesIt(item);
        Overwrite entry = entryFor(appliedSet(item), everyone());
        entry.allow &= ~quint64(ViewChannel);
        if (on) entry.deny |= ViewChannel;
        else entry.deny &= ~quint64(ViewChannel);
        if (!putEntry(item, entry)) return;

        if (!on) {
            permissionsChanged(item, saw);
            return;
        }

        // Made private: who may still see it is picked next, and only then
        // is the user told if they would not be among them.
        permissionsChanged(item, false);
        sightCheck_ = saw ? targetKey(item) : QString();
        openPicker(true, anchor);
    });

    connect(permissionsPane_, &ChannelPermissionsPane::accessRemoved, this, [this](const Overwrite& who) {
        using namespace synapsys::model;
        QStandardItem* item = currentItem();
        if (!item) return;
        const bool saw = seesIt(item);
        Overwrite entry = entryFor(appliedSet(item), who);
        entry.allow &= ~quint64(ViewChannel);
        if (!putEntry(item, entry)) return;
        permissionsChanged(item, saw);
    });

    connect(permissionsPane_, &ChannelPermissionsPane::removeRequested, this, [this](const Overwrite& who) {
        QStandardItem* item = currentItem();
        if (!item) return;
        const bool saw = seesIt(item);

        // Out of the list, and its entry gone, if it had one.
        Overwrite cleared;
        cleared.id = who.id;
        cleared.member = who.member;
        if (names(appliedSet(item), who) && !putEntry(item, cleared)) return;

        auto& listed = listed_[targetKey(item)];
        listed.erase(std::remove_if(listed.begin(), listed.end(), [&](const Overwrite& w) { return w.sameSubject(who); }), listed.end());
        permissionsChanged(item, saw);
    });

    connect(permissionsPane_, &ChannelPermissionsPane::addRequested, this, &ChannelsSection::openPicker);

    connect(picker_, &SubjectPicker::picked, this, [this](const QVector<Overwrite>& picked) {
        using namespace synapsys::model;
        QStandardItem* item = currentItem();
        if (!item || targetKey(item) != pickerTarget_) return;

        if (pickerForAccess_) {
            // Allowed to see it, whatever else their entry says.
            for (const Overwrite& who : picked) {
                Overwrite entry = entryFor(appliedSet(item), who);
                entry.allow |= ViewChannel;
                entry.deny &= ~quint64(ViewChannel);
                if (!putEntry(item, entry)) break;
            }
            permissionsChanged(item, false);
            return;
        }

        // Listed with nothing set yet; the first one picked is the one shown.
        auto& listed = listed_[targetKey(item)];
        const QVector<Overwrite> set = appliedSet(item);
        for (const Overwrite& who : picked)
            if (!names(set, who) && !names(listed, who)) listed.append(who);
        refreshPane();
        if (!picked.isEmpty()) permissionsPane_->selectSubject(picked.first());
    });

    connect(picker_, &SubjectPicker::closed, this, [this] {
        // Made private a moment ago: now it is known whether the user kept sight of it.
        const QString key = sightCheck_;
        sightCheck_.clear();
        QStandardItem* item = currentItem();
        if (!key.isEmpty() && item && targetKey(item) == key && !seesIt(item)) warnLosingSight(item);
    });

    // Styled before the tree is filled: expandAll() lays the rows out at
    // once, and with uniform row heights the first height it measures is the
    // one every row keeps. Measured unstyled, that is without the item padding.
    ensurePolished();

    workingModel = new QStandardItemModel(this);
    workingModel->setColumnCount(1);
    copyModelStructure(sourceModel, workingModel);
    loadPermissions();

    // The tree's own rows, with a lock on what is private.
    QAbstractItemDelegate* plain = ui->tree->itemDelegate();
    ui->tree->setItemDelegate(new SettingsTreeDelegate(ui->tree));
    delete plain;

    ui->tree->setModel(workingModel);
    // The row being edited is marked, whichever kind it is.
    ui->tree->setHighlightsCurrent(true);
    ui->tree->setHeaderHidden(true);
    ui->tree->setIndentation(0);
    ui->tree->expandAll();
    ui->tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->tree->setDragDropMode(QAbstractItemView::NoDragDrop);
    refreshLocks();

    // The order, as for roles: one place at a time, under the tree.
    btnUp_ = new QToolButton(this);
    btnUp_->setObjectName("btnMoveUp");
    btnUp_->setText(QStringLiteral("▲"));
    btnUp_->setToolTip(tr("tooltip.moveChannelUp"));

    btnDown_ = new QToolButton(this);
    btnDown_->setObjectName("btnMoveDown");
    btnDown_->setText(QStringLiteral("▼"));
    btnDown_->setToolTip(tr("tooltip.moveChannelDown"));

    ui->saveRow->insertWidget(0, btnUp_);
    ui->saveRow->insertWidget(1, btnDown_);

    connect(btnUp_, &QToolButton::clicked, this, [this] { step(true); });
    connect(btnDown_, &QToolButton::clicked, this, [this] { step(false); });

    connect(ui->btnAddCategory, &QPushButton::clicked, this, &ChannelsSection::onAddCategory);
    connect(ui->btnAddChannel,  &QPushButton::clicked, this, &ChannelsSection::onAddChannel);
    connect(ui->btnEdit,        &QPushButton::clicked, this, &ChannelsSection::onEditSelected);
    connect(ui->btnDelete,      &QPushButton::clicked, this, &ChannelsSection::onDeleteSelected);

    connect(ui->tree->selectionModel(), &QItemSelectionModel::currentChanged,
            this, &ChannelsSection::onCurrentChanged);

    connect(ui->btnSave,    &QPushButton::clicked, this, &ChannelsSection::save);
    connect(ui->btnDiscard, &QPushButton::clicked, this, &ChannelsSection::discard);

    // The server sends the tree out again after every change anyone makes.
    // It arrives as a reset and then one row at a time: one reload for all of
    // it, once the event loop is back, and none at all while this page is not
    // on screen (it reloads when it next is). An unread badge changes nothing here.
    auto queueReload = [this] {
        if (reloadQueued_) return;
        reloadQueued_ = true;
        QMetaObject::invokeMethod(this, [this] {
            reloadQueued_ = false;
            if (!isVisible()) {
                reloadWhenShown_ = true;
                return;
            }
            reloadIfUnchanged();
        }, Qt::QueuedConnection);
    };
    connect(sourceModel, &QAbstractItemModel::modelReset, this, queueReload);
    connect(sourceModel, &QAbstractItemModel::rowsInserted, this, queueReload);
    connect(sourceModel, &QAbstractItemModel::rowsRemoved, this, queueReload);
    connect(sourceModel, &QAbstractItemModel::dataChanged, this, [queueReload](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
        const bool badgesOnly = !roles.isEmpty() && std::all_of(roles.begin(), roles.end(), [](int role) {
            return role == UnreadBadge::ChannelUnreadRole || role == UnreadBadge::ChannelMentionCountRole;
        });
        if (!badgesOnly) queueReload();
    });

    // The sets come with the tree, and the names and ranks with the roles and the roster.
    if (session_) {
        connect(session_, &synapsys::session::ClientSession::permissionsChanged, this, queueReload);
        connect(session_, &synapsys::session::ClientSession::rolesChanged, this, &ChannelsSection::refreshPane);
    }
    // The roster changes a member at a time: a rename, a role given, someone
    // joining changes the names, colours and what may be edited here. All of a
    // burst is one refresh, once the event loop is back; a new picture is none.
    if (members_) {
        auto* refresh = new QTimer(this);
        refresh->setSingleShot(true);
        refresh->setInterval(0);
        connect(refresh, &QTimer::timeout, this, &ChannelsSection::refreshPane);
        const auto later = [refresh] { refresh->start(); };
        connect(members_, &QAbstractItemModel::modelReset, refresh, later);
        connect(members_, &QAbstractItemModel::rowsInserted, refresh, later);
        connect(members_, &QAbstractItemModel::rowsRemoved, refresh, later);
        connect(members_, &QAbstractItemModel::dataChanged, refresh,
                [refresh](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (roles.size() == 1 && roles.first() == AdminUserModel::AvatarRole) return;
            refresh->start();
        });
    }

    onCurrentChanged({}, {});
}

void ChannelsSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);

    // What the server sent while another page was showing.
    if (std::exchange(reloadWhenShown_, false)) reloadIfUnchanged();
}

void ChannelsSection::reloadIfUnchanged() {
    if (hasMeaningfulChanges() || saving_) return;

    // The tree is copied anew; the item selected stays selected, by its id.
    const QStandardItem* was = currentItem();
    const QString selected = getItemIdString(was);
    const bool selectedCategory = was && !was->parent();

    copyModelStructure(sourceModel, workingModel);
    loadPermissions();
    ui->tree->expandAll();
    refreshLocks();

    if (QStandardItem* again = findItem(selected, selectedCategory)) ui->tree->setCurrentIndex(again->index());
    onCurrentChanged(ui->tree->currentIndex(), {});
}

QStandardItem* ChannelsSection::findItem(const QString& key, bool category) const {
    if (key.isEmpty()) return nullptr;

    // Categories at the top, their channels one level down; threads are never copied here.
    for (int c = 0; c < workingModel->rowCount(); ++c) {
        QStandardItem* cat = workingModel->item(c);
        if (category) {
            if (getItemIdString(cat) == key) return cat;
            continue;
        }

        for (int r = 0; r < cat->rowCount(); ++r)
            if (getItemIdString(cat->child(r)) == key) return cat->child(r);
    }
    return nullptr;
}

void ChannelsSection::discard() {
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    permissions_ = serverPermissions_;
    listed_.clear();
    reloadIfUnchanged();
}

void ChannelsSection::save() {
    if (!hasMeaningfulChanges() || saving_) return;

    const QByteArray payload = buildBatchUpdatePayload();

    // A batch of nothing is refused, and would only make the server send
    // everyone the tree again: what changed may have come to nothing.
    if (QJsonDocument::fromJson(payload).object()["ops"].toArray().isEmpty()) return;

    // Nothing more is changed here until the server has answered.
    saving_ = true;
    setEnabled(false);
    emit requestChannelUpdate(payload);
}

void ChannelsSection::onSaveFailed() {
    if (moderationSaving_ && !saving_) {
        moderationSaving_ = false;
        moderation_->saved(false);
        return;
    }

    // Only an answer to a save made here: another admin's failed batch is not ours.
    if (!saving_) return;

    // The server applies a batch as far as it gets, so the operations kept
    // here no longer match what it has; sending them again would repeat the
    // ones that went through. What it has is shown instead.
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    permissions_ = serverPermissions_;
    listed_.clear();
    saving_ = false;
    setEnabled(true);
    reloadIfUnchanged();
    updateSaveButtons();

    synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.channelSaveFailed.title"),
                             tr("messageBox.channelSaveFailed.body"));
}

bool ChannelsSection::selectItem(quint64 id, bool category) {
    QStandardItem* found = findItem(QString::number(id), category);
    if (!found) return false;

    if (found->parent()) ui->tree->expand(found->parent()->index());
    ui->tree->setCurrentIndex(found->index());
    ui->tree->scrollTo(found->index());
    return true;
}

void ChannelsSection::updateSaveButtons() {
    ui->btnSave->setEnabled(hasMeaningfulChanges() && !saving_);
    ui->btnDiscard->setEnabled(hasMeaningfulChanges() && !saving_);
}

ChannelsSection::~ChannelsSection() {
    // Nothing the pane or the picker says reaches a section half taken down.
    permissionsPane_->disconnect(this);
    picker_->disconnect(this);

    delete workingModel;
    delete ui;
}

void ChannelsSection::copyModelStructure(const QStandardItemModel *src, QStandardItemModel *dst) {
    dst->clear();
    for (int r = 0; r < src->rowCount(); ++r) {
        if (auto *cat = src->item(r)) {
            dst->appendRow(deepClone(cat));
        }
    }
}

QStandardItem* ChannelsSection::deepClone(const QStandardItem *src, int depth) const {
    if (!src) return nullptr;

    auto *clone = src->clone();
    // Categories and their channels; a channel's threads are not edited here.
    if (depth >= 1) return clone;

    for (int i = 0; i < src->rowCount(); ++i) {
        if (auto *child = src->child(i)) {
            clone->appendRow(deepClone(child, depth + 1));
        }
    }
    return clone;
}

QString ChannelsSection::getItemIdString(const QStandardItem *item) const {
    if (!item) return {};
    QVariant v = item->data(PersistentIdRole);
    if (v.userType() == QMetaType::QString) return v.toString();
    if (v.canConvert<qlonglong>()) return QString::number(v.toULongLong());
    return {};
}

bool ChannelsSection::isTempId(const QString &idStr) const {
    return idStr.startsWith("temp-");
}

void ChannelsSection::onAddCategory() {
    synapsys::ui::askForText(this, tr("label.newCategoryTitle"), tr("label.categoryNameLabel"), QString(), [this](QString name) {
        name = name.trimmed();
        if (name.isEmpty()) return;

        QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

        auto *catItem = new QStandardItem(name);
        catItem->setData(tempId, PersistentIdRole);
        workingModel->appendRow(catItem);
        tempIdToItem[tempId] = catItem;

        addCreateCategoryOp(tempId, name);

        ui->tree->expandAll();
        ui->tree->setCurrentIndex(catItem->index());
        updateSaveButtons();
    });
}

void ChannelsSection::addCreateCategoryOp(const QString &tempId, const QString &name) {
    operations.emplace_back(
        Operation::Type::CreateCategory,
        tempId,
        0,
        QString{},
        name
        );
}

void ChannelsSection::onAddChannel() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid() || idx.parent().isValid()) {
        synapsys::ui::showNotice(this, QMessageBox::Information, tr("label.actionRequiredTitle"), tr("errorMsg.selectCategoryFirst"));
        return;
    }

    // Held as a persistent index: the tree can be rebuilt while the dialog is open.
    const QPersistentModelIndex category(idx);
    auto* dialog = new CreateChannelDialog(idx.data().toString());

    // One rules channel to a server, counting one about to be made.
    for (int cat = 0; cat < workingModel->rowCount(); ++cat)
        for (int r = 0; r < workingModel->item(cat)->rowCount(); ++r)
            if (workingModel->item(cat)->child(r)->data(ChannelTypeRole).toInt() == static_cast<int>(synapsys::model::ChannelType::Rules))
                dialog->setTypeUnavailable(synapsys::model::ChannelType::Rules, tr("label.rulesChannelExists"));

    connect(dialog, &QDialog::accepted, this, [this, dialog, category] {
        const QString name = dialog->name();
        if (name.isEmpty() || !category.isValid()) return;

        QStandardItem *catItem = workingModel->itemFromIndex(category);
        QString parentIdStr = getItemIdString(catItem);

        QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

        auto *chItem = new QStandardItem(name);
        chItem->setData(tempId, PersistentIdRole);
        chItem->setData(static_cast<int>(dialog->type()), ChannelTypeRole);
        catItem->appendRow(chItem);
        tempIdToItem[tempId] = chItem;

        addCreateChannelOp(tempId, parentIdStr, name, dialog->type());

        // Made synced: it follows its category, private or not.
        refreshLocks();
        ui->tree->expand(category);
        ui->tree->setCurrentIndex(chItem->index());
        updateSaveButtons();
    });

    // It shows its own heading, as the board has it.
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void ChannelsSection::addCreateChannelOp(const QString &tempId, const QString &parentIdStr, const QString &name,
                                         synapsys::model::ChannelType type) {
    Operation op(
        Operation::Type::CreateChannel,
        tempId,
        0,
        parentIdStr,
        name
    );
    op.channelType = type;
    operations.push_back(op);
}

void ChannelsSection::onEditSelected() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid()) return;

    QStandardItem *item = workingModel->itemFromIndex(idx);
    if (!item) return;

    const QString oldName = item->text();
    const QPersistentModelIndex target(idx);
    synapsys::ui::askForText(this, tr("label.renameTitle"), tr("label.newNameLabel"), oldName, [this, target, oldName](QString newName) {
        newName = newName.trimmed();
        if (newName.isEmpty() || newName == oldName || !target.isValid()) return;

        QStandardItem *item = workingModel->itemFromIndex(target);
        item->setText(newName);

        addUpdateOp(item, newName);
        updateSaveButtons();
        refreshPane();
    });
}

void ChannelsSection::addUpdateOp(QStandardItem *item, const QString &newName) {
    QString idStr = getItemIdString(item);
    if (idStr.isEmpty()) return;

    bool isCat = !item->parent();

    QString temp;
    uint64_t realId = 0;

    if (isTempId(idStr)) {
        temp = idStr;
    } else {
        realId = idStr.toULongLong();
    }

    operations.emplace_back(
        isCat ? Operation::Type::UpdateCategory : Operation::Type::UpdateChannel,
        temp,
        realId,
        QString{},
        newName
    );
}

void ChannelsSection::onDeleteSelected() {
    QModelIndex idx = ui->tree->currentIndex();
    if (!idx.isValid()) return;

    QStandardItem *item = workingModel->itemFromIndex(idx);
    if (!item) return;

    // Their messages go with them, so it says so.
    const QString name = item->text();
    const QString msg = idx.parent().isValid() ? tr("label.deleteChannelConfirmMsg").arg(name)
                                               : tr("label.deleteCategoryConfirmMsg").arg(name);

    const QPersistentModelIndex target(idx);
    synapsys::ui::askToConfirm(this, tr("label.confirmTitle"), msg, [this, target] {
        if (!target.isValid()) return;
        addDeleteOp(workingModel->itemFromIndex(target));

        // Remove from model
        if (!target.parent().isValid()) {
            workingModel->removeRow(target.row());
        } else {
            QStandardItem *parent = workingModel->itemFromIndex(target.parent());
            parent->removeRow(target.row());
        }
        updateSaveButtons();
        refreshPane();
    });
}

void ChannelsSection::addDeleteOp(QStandardItem *item) {
    QString idStr = getItemIdString(item);
    if (idStr.isEmpty()) return;

    bool isCat = !item->parent();

    // What was not made yet goes from the batch, every operation on it with
    // it: a channel made in a category that is deleted is deleted too, and
    // its item with the category's, so nothing may point at it afterwards.
    QSet<QString> unmade;
    if (isTempId(idStr)) unmade.insert(idStr);
    for (int i = 0; i < item->rowCount(); ++i) {
        const QString childId = getItemIdString(item->child(i));
        if (isTempId(childId)) unmade.insert(childId);
    }

    if (!unmade.isEmpty()) {
        operations.erase(std::remove_if(operations.begin(), operations.end(),
                                        [&](const Operation &op) { return unmade.contains(op.tempId); }),
                         operations.end());
        for (const QString& id : unmade) tempIdToItem.remove(id);
    }

    if (!isTempId(idStr)) {
        operations.emplace_back(
            isCat ? Operation::Type::DeleteCategory : Operation::Type::DeleteChannel,
            QString{},
            idStr.toULongLong(),
            QString{},
            QString{}
        );
    }
}

void ChannelsSection::onCurrentChanged(const QModelIndex &current, const QModelIndex &) {
    using namespace synapsys::model;
    bool hasSel = current.isValid();
    bool isCat  = hasSel && !current.parent().isValid();
    const bool structure = session_ && session_->can(ManageChannels);

    ui->btnAddCategory->setEnabled(structure);
    ui->btnAddChannel->setEnabled(structure && isCat);
    ui->btnEdit->setEnabled(structure && hasSel);
    ui->btnDelete->setEnabled(structure && hasSel);
    updateOrderButtons();
    updateSaveButtons();
    refreshPane();
}

bool ChannelsSection::stepTarget(bool up, QModelIndex& parent, int& row) const {
    const QModelIndex current = ui->tree->currentIndex();
    if (!current.isValid()) return false;

    const QModelIndex from = current.parent();
    const int count = workingModel->rowCount(from);

    if (!from.isValid()) {
        // A category, swapped with the one beside it.
        if (up ? current.row() == 0 : current.row() == count - 1) return false;
        parent = QModelIndex();
        row = up ? current.row() - 1 : current.row() + 2;
    } else if (up ? current.row() > 0 : current.row() < count - 1) {
        parent = from;
        row = up ? current.row() - 1 : current.row() + 2;
    } else {
        // Past the end of its category, into the next one along.
        const int next = from.row() + (up ? -1 : 1);
        if (next < 0 || next >= workingModel->rowCount()) return false;
        parent = workingModel->index(next, 0);
        row = up ? workingModel->rowCount(parent) : 0;
    }
    return canMove(current, parent);
}

void ChannelsSection::step(bool up) {
    QModelIndex parent;
    int row = -1;
    if (stepTarget(up, parent, row)) moveItem(ui->tree->currentIndex(), parent, row);
}

void ChannelsSection::updateOrderButtons() {
    QModelIndex parent;
    int row = -1;
    btnUp_->setEnabled(stepTarget(true, parent, row));
    btnDown_->setEnabled(stepTarget(false, parent, row));
}

bool ChannelsSection::hasMeaningfulChanges() const {
    return !operations.empty() || layoutChanged_ || !permissionOps().empty();
}

bool ChannelsSection::canMove(const QModelIndex& item, const QModelIndex& parent) const {
    using namespace synapsys::model;
    if (!item.isValid() || item.model() != workingModel || saving_) return false;
    if (!session_ || !session_->can(ManageChannels)) return false;

    // A category stays among the categories, and a channel goes into one.
    // Into another category it keeps what applied to it, unless the user
    // has it follow the new one, which is asked once it has moved.
    if (!item.parent().isValid()) return !parent.isValid();
    return parent.isValid() && parent.model() == workingModel && !parent.parent().isValid();
}

bool ChannelsSection::moveItem(const QModelIndex& index, const QModelIndex& parent, int row) {
    if (!canMove(index, parent)) return false;

    QStandardItem* item = workingModel->itemFromIndex(index);
    QStandardItem* from = item->parent() ? item->parent() : workingModel->invisibleRootItem();
    QStandardItem* to = parent.isValid() ? workingModel->itemFromIndex(parent) : workingModel->invisibleRootItem();
    const int fromRow = index.row();
    row = std::clamp(row, 0, to->rowCount());
    if (from == to) {
        if (row == fromRow || row == fromRow + 1) return false; // where it already is
        if (row > fromRow) --row;
    }

    const bool category = from == workingModel->invisibleRootItem();
    const bool wasExpanded = ui->tree->isExpanded(index);

    // What applied to a channel before it changes category, to keep or compare.
    const QVector<Overwrite> applied = category ? QVector<Overwrite>() : appliedSet(item);

    // Taken and put back, the same item: its children, its data and every
    // pointer to it stay as they were.
    to->insertRow(row, from->takeRow(fromRow));
    if (category) ui->tree->setExpanded(item->index(), wasExpanded);
    else ui->tree->expand(to->index());
    ui->tree->setCurrentIndex(item->index());

    layoutChanged_ = true;
    if (!category && from != to) settleMovedChannel(item, applied);

    refreshLocks();
    updateOrderButtons();
    updateSaveButtons();
    refreshPane();
    return true;
}

void ChannelsSection::settleMovedChannel(QStandardItem* channel, const QVector<Overwrite>& applied) {
    // One made in this batch is made where it ends up, and follows it.
    const QString key = getItemIdString(channel);
    if (isTempId(key) || !channel->parent()) return;

    const QString categoryKey = getItemIdString(channel->parent());
    const QVector<Overwrite> there = permissions_.categories.value(categoryKey);
    const bool mayChoose = session_ && session_->can(synapsys::model::ManagePermissions);
    ChannelSet& set = permissions_.channels[key];

    // Nothing would change by following: it follows, if the user may say so.
    if (mayChoose && sameSet(applied, there)) {
        set = ChannelSet{};
        return;
    }

    // Otherwise it keeps what applied, as a copy of its own, until the user says otherwise.
    set.synced = false;
    set.own = applied;
    if (!mayChoose) return;

    const QString channelName = channel->text();
    const QString categoryName = channel->parent()->text();
    auto* box = new QMessageBox(QMessageBox::Question, tr("messageBox.moveSync.title"),
                                tr("messageBox.moveSync.body").arg(channelName, categoryName));
    box->setTextFormat(Qt::PlainText);
    QPushButton* follow = box->addButton(synapsys::ui::literalMnemonic(tr("button.syncWithCategoryNamed").arg(categoryName)),
                                         QMessageBox::AcceptRole);
    QPushButton* keep = box->addButton(tr("button.keepPermissions"), QMessageBox::RejectRole);
    box->setDefaultButton(keep);
    box->setEscapeButton(keep);

    // Answered for the channel by its id, and only while it is still where it was moved to.
    connect(box, &QMessageBox::buttonClicked, this, [this, follow, key, categoryKey](QAbstractButton* answer) {
        if (answer != follow || saving_) return;

        QStandardItem* channel = findItem(key, false);
        if (!channel || getItemIdString(channel->parent()) != categoryKey) return;

        const bool saw = seesIt(channel);
        permissions_.channels[key] = ChannelSet{};
        permissionsChanged(channel, saw);
    });
    synapsys::ui::Overlay::open(box, this);
}

void ChannelsSection::loadPermissions() {
    serverPermissions_ = PermissionState{};
    serverCategoryOf_.clear();

    // Every category and channel the tree holds, as the server sent their sets with it.
    for (int c = 0; session_ && c < workingModel->rowCount(); ++c) {
        const QStandardItem* category = workingModel->item(c);
        const QString categoryKey = getItemIdString(category);
        if (!isTempId(categoryKey))
            serverPermissions_.categories.insert(categoryKey, session_->overwritesFor(categoryKey.toULongLong(), true));

        for (int r = 0; r < category->rowCount(); ++r) {
            const QString key = getItemIdString(category->child(r));
            if (isTempId(key)) continue;

            const quint64 id = key.toULongLong();
            ChannelSet set;
            set.synced = session_->channelSynced(id);
            if (!set.synced) set.own = session_->overwritesFor(id, false);
            serverPermissions_.channels.insert(key, set);
            serverCategoryOf_.insert(key, categoryKey);
        }
    }

    permissions_ = serverPermissions_;
}

QVector<Overwrite> ChannelsSection::appliedSet(const QStandardItem* item) const {
    if (!item) return {};
    if (!item->parent()) return permissions_.categories.value(getItemIdString(item));

    const ChannelSet set = permissions_.channels.value(getItemIdString(item));
    return set.synced ? permissions_.categories.value(getItemIdString(item->parent())) : set.own;
}

QVector<Overwrite> ChannelsSection::setBeforeChanges(const QStandardItem* item) const {
    if (!item) return {};
    const QString key = getItemIdString(item);
    if (!item->parent()) return isTempId(key) ? QVector<Overwrite>() : serverPermissions_.categories.value(key);

    // A channel's changes come after the categories' and the layout.
    const ChannelSet set = afterLayout(item);
    return set.synced ? permissions_.categories.value(getItemIdString(item->parent())) : set.own;
}

ChannelsSection::ChannelSet ChannelsSection::afterLayout(const QStandardItem* channel) const {
    // One made in this batch is made where it is, following its category.
    const QString key = getItemIdString(channel);
    if (isTempId(key)) return ChannelSet{};

    // Moved to another category, it follows it if the layout says so, and
    // keeps what applied to it otherwise.
    const ChannelSet before = serverPermissions_.channels.value(key);
    const QString was = serverCategoryOf_.value(key);
    if (was == getItemIdString(channel->parent())) return before;

    ChannelSet moved;
    moved.synced = permissions_.channels.value(key).synced;
    if (!moved.synced) moved.own = before.synced ? serverPermissions_.categories.value(was) : before.own;
    return moved;
}

bool ChannelsSection::isSynced(const QStandardItem* channel) const {
    return permissions_.channels.value(getItemIdString(channel)).synced;
}

QString ChannelsSection::targetKey(const QStandardItem* item) const {
    return (item && item->parent() ? QStringLiteral("h") : QStringLiteral("c")) + getItemIdString(item);
}

bool ChannelsSection::putEntry(QStandardItem* item, const Overwrite& entry) {
    using namespace synapsys::model;
    const QString key = getItemIdString(item);
    const QVector<Overwrite> applied = appliedSet(item);
    const QVector<Overwrite> changed = withEntry(applied, entry);

    // A set names a bounded number of members; the server refuses one more.
    const auto namedMembers = std::count_if(changed.cbegin(), changed.cend(), [](const Overwrite& w) { return w.member; });
    if (entry.member && (entry.allow != 0 || entry.deny != 0) && namedMembers > kMaxMemberOverwrites) {
        synapsys::ui::showNotice(this, QMessageBox::Information, tr("messageBox.tooManyMembers.title"),
                                 tr("messageBox.tooManyMembers.body").arg(kMaxMemberOverwrites));
        return false;
    }

    if (!item->parent()) {
        permissions_.categories.insert(key, changed);
        return true;
    }

    // A synced channel takes a copy of its category's set with the change, as
    // the server will; taking away what the category does not name changes nothing.
    ChannelSet& set = permissions_.channels[key];
    if (set.synced && entry.allow == 0 && entry.deny == 0 && !names(applied, entry)) return true;
    set.synced = false;
    set.own = changed;
    return true;
}

void ChannelsSection::permissionsChanged(QStandardItem* item, bool sawBefore) {
    refreshLocks();
    updateSaveButtons();
    refreshPane();
    if (sawBefore && item && !seesIt(item)) warnLosingSight(item);
}

bool ChannelsSection::seesIt(const QStandardItem* item) const {
    if (!session_ || !item) return true;
    const auto& user = session_->user();
    const quint64 held = synapsys::model::channelPermissions(session_->roles(), user.roles(), session_->isOwner(),
                                                             static_cast<quint64>(user.userId()), appliedSet(item));
    return synapsys::model::hasPermission(held, synapsys::model::ViewChannel);
}

void ChannelsSection::warnLosingSight(const QStandardItem* item) {
    // The item's name is anyone's text: shown as it is, never as markup.
    auto* box = new QMessageBox(QMessageBox::Warning, tr("messageBox.loseSight.title"),
                                tr("messageBox.loseSight.body").arg(item->text()), QMessageBox::Ok);
    box->setTextFormat(Qt::PlainText);
    synapsys::ui::Overlay::open(box, this);
}

quint64 ChannelsSection::grantableIn(const QStandardItem* item) const {
    using namespace synapsys::model;
    if (!session_ || !item) return 0;

    // What the user holds there when the server comes to its changes: each
    // changed entry is sent once, and checked against what applied before it.
    const auto& user = session_->user();
    const quint64 held = channelPermissions(session_->roles(), user.roles(), session_->isOwner(),
                                            static_cast<quint64>(user.userId()), setBeforeChanges(item));
    if (held & Administrator) return kChannelPermissions;
    if (!item->parent()) return held & kChannelPermissions;

    const auto type = static_cast<ChannelType>(item->data(ChannelTypeRole).toInt());
    return permissionsIn(type, held) & kChannelPermissions;
}

quint64 ChannelsSection::shownIn(const QStandardItem* item) const {
    using namespace synapsys::model;
    if (!item || !item->parent()) return kChannelPermissions;

    // The messages' permissions and its kind's own pair, as far as they mean anything in it.
    const auto type = static_cast<ChannelType>(item->data(ChannelTypeRole).toInt());
    const quint64 offered = (kChannelPermissions & ~kContentPermissions) | createPermission(type) | managePermission(type);
    return offered & permissionsIn(type, kChannelPermissions);
}

ChannelsSection::SubjectInfo ChannelsSection::describe(const Overwrite& who) const {
    using namespace synapsys::model;
    SubjectInfo info;

    if (!who.member) {
        const auto role = session_ ? session_->role(who.id) : std::nullopt;
        if (!role) {
            info.name = tr("label.unknownRole");
            return info;
        }

        info.name = role->name;
        info.colour = role->color ? QColor::fromRgb(role->color) : QColor();
        info.position = role->position;
        info.editable = !role->divider && (role->isEveryone() || session_->canManage(*role));
        return info;
    }

    // A member by the roster: their name, their colour, and whether they are below the user.
    info.name = tr("label.unknownMember");
    if (const AdminUserEntry* entry = members_ ? members_->entryFor(static_cast<qint64>(who.id)) : nullptr) {
        info.name = entry->displayName.isEmpty() ? entry->username : entry->displayName;
        info.colour = entry->colour;
        info.editable = session_ && entry->userId != session_->user().userId() && session_->outranks(entry->roles);
    }
    return info;
}

QStandardItem* ChannelsSection::currentItem() const {
    const QModelIndex index = ui->tree->currentIndex();
    return index.isValid() ? workingModel->itemFromIndex(index) : nullptr;
}

void ChannelsSection::refreshPane() {
    using namespace synapsys::model;
    QStandardItem* item = currentItem();

    itemGlyph_->setVisible(item && item->parent());
    tabOverview_->setVisible(item);
    tabPermissions_->setVisible(item);
    if (!item) {
        itemTitle_->setFullText(QString());
        ui->itemPages->setCurrentWidget(ui->emptyPage);
        return;
    }

    // Its name, long ones cut short, and a channel's kind before it.
    const bool category = !item->parent();
    const auto type = static_cast<ChannelType>(item->data(ChannelTypeRole).toInt());
    itemTitle_->setFullText(item->text());
    itemTitle_->setToolTip(synapsys::ui::plainToolTip(item->text()));
    if (!category) {
        const qreal ratio = devicePixelRatioF();
        itemGlyph_->setPixmap(ChannelItemDelegate::typeGlyph(type, 18, palette().text().color(), ratio));
    }

    overviewName_->setText(item->text());
    overviewType_->setText(category ? tr("label.typeCategory") : typeName(type));

    // A saved channel's slow mode and lock; not a category's, nor one not yet saved. Edits on
    // the same channel are kept while the tree comes again.
    const QString persistent = item->data(PersistentIdRole).toString();
    const quint64 channelId = category || persistent.startsWith(QLatin1String("temp-")) ? 0 : persistent.toULongLong();
    if (!(moderation_->channel() == channelId && moderation_->dirty())) moderation_->showFor(channelId);

    tabOverview_->setChecked(!onPermissionsTab_);
    tabPermissions_->setChecked(onPermissionsTab_);
    if (!onPermissionsTab_) {
        ui->itemPages->setCurrentWidget(ui->overviewPage);
        return;
    }

    // The Permissions: the set that applies, and everyone it names.
    ChannelPermissionsPane::View view;
    view.category = category;
    view.targetName = item->text();
    view.type = type;
    view.set = appliedSet(item);
    view.canEdit = session_ && session_->can(ManagePermissions) && !saving_;
    view.isPrivate = isPrivateSet(view.set);
    view.shown = shownIn(item);
    view.grantable = grantableIn(item);

    if (category) {
        for (int r = 0; r < item->rowCount(); ++r)
            (isSynced(item->child(r)) ? view.following : view.ownSettings) << item->child(r)->text();
    } else {
        view.synced = isSynced(item);
        view.categoryName = item->parent()->text();
    }

    const auto subject = [this](const Overwrite& w) {
        const SubjectInfo info = describe(w);
        ChannelPermissionsPane::Subject s;
        s.who.id = w.id;
        s.who.member = w.member;
        s.name = info.name;
        s.colour = info.colour;
        s.editable = info.editable;
        return std::make_pair(s, info.position);
    };

    // @everyone first, then roles from the highest down, then members by name.
    QVector<Overwrite> named = view.set;
    for (const Overwrite& w : listed_.value(targetKey(item)))
        if (!names(named, w)) named.append(w);

    QVector<std::pair<ChannelPermissionsPane::Subject, int>> roles, members;
    for (const Overwrite& w : std::as_const(named))
        if (!w.isEveryone()) (w.member ? members : roles).append(subject(w));
    std::stable_sort(roles.begin(), roles.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::stable_sort(members.begin(), members.end(), [](const auto& a, const auto& b) {
        return a.first.name.compare(b.first.name, Qt::CaseInsensitive) < 0;
    });

    view.subjects.append(subject(everyone()).first);
    for (const auto& r : std::as_const(roles)) view.subjects.append(r.first);
    for (const auto& m : std::as_const(members)) view.subjects.append(m.first);

    // Who may see it, in the same order: those the set allows View Channel.
    for (const auto& s : std::as_const(view.subjects))
        if (!s.who.isEveryone() && (entryFor(view.set, s.who).allow & ViewChannel)) view.access.append(s);

    permissionsPane_->setView(view);
    ui->itemPages->setCurrentWidget(permissionsPane_);
}

void ChannelsSection::refreshLocks() {
    // Set only where it changes, so the tree repaints no more than it must.
    const auto mark = [this](QStandardItem* item) {
        const bool locked = isPrivateSet(appliedSet(item));
        if (item->data(kPrivateRole).toBool() != locked) item->setData(locked, kPrivateRole);

        // A channel's slow mode and lock, as the tree has them.
        if (!item->parent() || !session_) return;
        const auto m = session_->moderation(item->data(PersistentIdRole).toString().toULongLong());
        const bool slow = m.slowSeconds > 0, held = m.lockActive(QDateTime::currentMSecsSinceEpoch());
        if (item->data(ChannelSlowModeRole).toBool() != slow) item->setData(slow, ChannelSlowModeRole);
        if (item->data(ChannelLockedRole).toBool() != held) item->setData(held, ChannelLockedRole);
    };

    for (int c = 0; c < workingModel->rowCount(); ++c) {
        QStandardItem* category = workingModel->item(c);
        mark(category);
        for (int r = 0; r < category->rowCount(); ++r) mark(category->child(r));
    }
}

void ChannelsSection::openPicker(bool forAccess, const QRect& anchor) {
    using namespace synapsys::model;
    QStandardItem* item = currentItem();
    if (!item || !session_) return;

    // Who is there already: allowed to see it, or listed on the left.
    const QVector<Overwrite> set = appliedSet(item);
    QVector<Overwrite> present;
    for (const Overwrite& w : set)
        if (!forAccess || (w.allow & ViewChannel)) present.append(w);
    if (!forAccess) present += listed_.value(targetKey(item));

    // Roles below the user's own, none the owner's and no divider; @everyone is always listed.
    QVector<RoleDef> everyRole = session_->roles();
    std::sort(everyRole.begin(), everyRole.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    QVector<SubjectPicker::Candidate> roles;
    for (const RoleDef& r : std::as_const(everyRole)) {
        Overwrite who;
        who.id = r.id;
        if (r.divider || r.isBuiltin() || !session_->canManage(r) || names(present, who)) continue;
        roles.append({ who, r.name, QString(), r.color ? QColor::fromRgb(r.color) : QColor() });
    }

    // Members the user outranks: never themselves, never the owner, nobody banned.
    QVector<SubjectPicker::Candidate> members;
    for (int r = 0; members_ && r < members_->rowCount(); ++r) {
        const AdminUserEntry* entry = members_->entryAt(r);
        if (!entry || entry->banned || entry->userId <= 0 || entry->userId == session_->user().userId()) continue;
        if (!session_->outranks(entry->roles)) continue;

        Overwrite who;
        who.id = static_cast<quint64>(entry->userId);
        who.member = true;
        if (names(present, who)) continue;

        const bool named = !entry->displayName.isEmpty();
        members.append({ who, named ? entry->displayName : entry->username, named ? entry->username : QString(),
                         entry->colour });
    }
    std::stable_sort(members.begin(), members.end(), [](const SubjectPicker::Candidate& a, const SubjectPicker::Candidate& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });

    pickerForAccess_ = forAccess;
    pickerTarget_ = targetKey(item);
    picker_->popUp(roles, members, anchor);
}

std::vector<ChannelsSection::Operation> ChannelsSection::permissionOps() const {
    using namespace synapsys::model;
    std::vector<Operation> out;

    // One target's changed entries, those that only give first and those that only take last.
    const auto diff = [this, &out](const QString& key, bool category, const QVector<Overwrite>& from, const QVector<Overwrite>& to) {
        QVector<Overwrite> subjects = from;
        for (const Overwrite& w : to)
            if (!names(subjects, w)) subjects.append(w);

        QVector<std::pair<int, Overwrite>> changes;
        for (const Overwrite& subject : std::as_const(subjects)) {
            const Overwrite a = entryFor(from, subject);
            const Overwrite b = entryFor(to, subject);
            if (a.allow == b.allow && a.deny == b.deny) continue;

            const quint64 gives = (b.allow & ~a.allow) | (a.deny & ~b.deny);
            const quint64 takes = (a.allow & ~b.allow) | (b.deny & ~a.deny);
            int rank = takes == 0 ? 1 : gives == 0 ? 3 : 2;
            if (b.isEveryone() && rank == 1) rank = 0;
            if (b.isEveryone() && rank == 3) rank = 4;
            changes.append({ rank, b });
        }
        std::stable_sort(changes.begin(), changes.end(), [](const auto& x, const auto& y) { return x.first < y.first; });

        for (const auto& change : std::as_const(changes)) {
            const Overwrite& entry = change.second;
            const bool clearing = entry.allow == 0 && entry.deny == 0;
            Operation op(clearing ? Operation::Type::ClearPermissions : Operation::Type::SetPermissions,
                         isTempId(key) ? key : QString{}, isTempId(key) ? 0 : key.toULongLong());
            op.category = category;
            op.subjectId = entry.id;
            op.member = entry.member;
            op.allow = entry.allow;
            op.deny = entry.deny;
            out.push_back(op);
        }
    };

    // Categories first: a channel that follows one, or copies it, takes it as it ends up.
    for (int c = 0; c < workingModel->rowCount(); ++c) {
        const QString key = getItemIdString(workingModel->item(c));
        const QVector<Overwrite> before = isTempId(key) ? QVector<Overwrite>() : serverPermissions_.categories.value(key);
        diff(key, true, before, permissions_.categories.value(key));
    }

    for (int c = 0; c < workingModel->rowCount(); ++c) {
        const QStandardItem* category = workingModel->item(c);
        const QString categoryKey = getItemIdString(category);

        for (int r = 0; r < category->rowCount(); ++r) {
            const QString key = getItemIdString(category->child(r));
            const bool made = isTempId(key);
            const ChannelSet now = permissions_.channels.value(key);

            // As the layout leaves it, following its category or holding a set of its own.
            const ChannelSet laid = afterLayout(category->child(r));
            const bool follows = laid.synced;
            const QVector<Overwrite>& base = laid.own;

            const auto addressed = [&](Operation::Type type) {
                return Operation(type, made ? key : QString{}, made ? 0 : key.toULongLong());
            };

            if (now.synced) {
                if (!follows) out.push_back(addressed(Operation::Type::SyncPermissions));
                continue;
            }

            if (!follows) {
                diff(key, false, base, now.own);
                continue;
            }

            // Following, and to hold a set of its own: the first change takes
            // the copy; with none, it is taken on its own.
            const size_t sent = out.size();
            diff(key, false, permissions_.categories.value(categoryKey), now.own);
            if (out.size() == sent) out.push_back(addressed(Operation::Type::DetachPermissions));
        }
    }

    return out;
}

QStringList ChannelsSection::syncedMoves() const {
    QStringList out;
    for (int c = 0; c < workingModel->rowCount(); ++c) {
        const QStandardItem* category = workingModel->item(c);
        const QString categoryKey = getItemIdString(category);
        for (int r = 0; r < category->rowCount(); ++r) {
            const QString key = getItemIdString(category->child(r));
            if (!isTempId(key) && serverCategoryOf_.value(key) != categoryKey && permissions_.channels.value(key).synced)
                out << key;
        }
    }
    return out;
}

QByteArray ChannelsSection::buildBatchUpdatePayload() const {
    QJsonArray opsArray;

    // What is made comes first, so everything after can name it, and a
    // channel is made in the category it is in by now.
    std::vector<Operation> ordered;
    for (const auto &op : operations)
        if (op.type == Operation::Type::CreateCategory) ordered.push_back(op);

    for (const auto &op : operations) {
        if (op.type != Operation::Type::CreateChannel) continue;
        QStandardItem* item = tempIdToItem.value(op.tempId, nullptr);
        if (!item || !item->parent()) continue;
        Operation placed = op;
        placed.parentId = getItemIdString(item->parent());
        ordered.push_back(placed);
    }

    for (const auto &op : operations)
        if (op.type != Operation::Type::CreateCategory && op.type != Operation::Type::CreateChannel) ordered.push_back(op);

    const auto toJson = [](const Operation& op) {
        QJsonObject obj;

        QString typeStr;
        switch (op.type) {
        case Operation::Type::CreateCategory:       typeStr = "create_category"; break;
        case Operation::Type::UpdateCategory:       typeStr = "update_category"; break;
        case Operation::Type::DeleteCategory:       typeStr = "delete_category"; break;
        case Operation::Type::CreateChannel:        typeStr = "create_channel";  break;
        case Operation::Type::UpdateChannel:        typeStr = "update_channel";  break;
        case Operation::Type::DeleteChannel:        typeStr = "delete_channel";  break;
        case Operation::Type::SetPermissions:       typeStr = "set_permissions"; break;
        case Operation::Type::ClearPermissions:     typeStr = "clear_permissions"; break;
        case Operation::Type::SyncPermissions:      typeStr = "sync_permissions"; break;
        case Operation::Type::DetachPermissions:    typeStr = "detach_permissions"; break;
        }
        obj["type"] = typeStr;

        // About a role by "roleId", about a member by "userId".
        if (op.type == Operation::Type::SetPermissions || op.type == Operation::Type::ClearPermissions) {
            obj["kind"] = op.category ? "category" : "channel";
            obj[op.member ? "userId" : "roleId"] = QString::number(op.subjectId);
            if (op.type == Operation::Type::SetPermissions) {
                obj["allow"] = QString::number(op.allow);
                obj["deny"]  = QString::number(op.deny);
            }
        }

        // Send identifier: client_id if temp, real id otherwise
        if (!op.tempId.isEmpty()) {
            obj["client_id"] = op.tempId;
        } else if (op.id != 0) {
            obj["id"] = QString::number(op.id);
        }

        // Category parent for channels
        if ((op.type == Operation::Type::CreateChannel ||
             op.type == Operation::Type::UpdateChannel) &&
            !op.parentId.isEmpty()) {
            obj["category_id"] = op.parentId;
        }

        if (!op.name.isEmpty()) {
            obj["name"] = op.name;
        }

        if (op.type == Operation::Type::CreateChannel)
            obj["channel_type"] = synapsys::model::channelTypeKey(op.channelType);

        return obj;
    };

    for (const auto &op : ordered) opsArray.append(toJson(op));

    // The order, once anything was moved: every category and its channels as
    // they stand, made ones by the ids they were made under. Before any
    // permission changes, so the server checks the moves against the sets the
    // user saw them in; a moved channel listed under "sync" follows where it went.
    if (layoutChanged_) {
        QJsonArray layout;
        for (int r = 0; r < workingModel->rowCount(); ++r) {
            const QStandardItem* category = workingModel->item(r);
            QJsonArray channels;
            for (int c = 0; c < category->rowCount(); ++c) channels.append(getItemIdString(category->child(c)));
            layout.append(QJsonObject{ {"category", getItemIdString(category)}, {"channels", channels} });
        }

        QJsonObject op{ {"type", "set_layout"}, {"layout", layout} };
        const QStringList sync = syncedMoves();
        if (!sync.isEmpty()) op["sync"] = QJsonArray::fromStringList(sync);
        opsArray.append(op);
    }

    for (const auto &op : permissionOps()) opsArray.append(toJson(op));

    QJsonObject root;
    root["ops"] = opsArray;

    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void ChannelsSection::onSaved(const QHash<QString, uint64_t> &tempToReal) {
    // The Overview's slow mode and lock: their answer, and the tree that follows shows them.
    if (moderationSaving_ && !saving_) {
        moderationSaving_ = false;
        moderation_->saved(true);
        return;
    }

    // Only an answer to a save made here: a batch someone else saved must not
    // put this page's unsaved working copy in place of the server's tree.
    if (!saving_) return;

    for (auto it = tempToReal.constBegin(); it != tempToReal.constEnd(); ++it) {
        QString temp = it.key();
        uint64_t real = it.value();

        if (QStandardItem *item = tempIdToItem.value(temp, nullptr)) {
            item->setData(QString::number(real), PersistentIdRole);
        }
    }

    sourceModel->clear();
    sourceModel->setColumnCount(1);

    for (int r = 0; r < workingModel->rowCount(); ++r) {
        if (QStandardItem *cat = workingModel->item(r)) {
            sourceModel->appendRow(deepClone(cat));
        }
    }

    // Sent and applied: what is shown is now what the server has. Its sets
    // come with the tree it sends out next, which shows them here.
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    saving_ = false;
    listed_.clear();
    loadPermissions();
    setEnabled(true);
    refreshLocks();
    updateSaveButtons();
    refreshPane();
}
