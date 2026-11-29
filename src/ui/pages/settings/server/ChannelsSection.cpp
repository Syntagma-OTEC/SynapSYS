#include "ChannelsSection.h"
#include "src/ui/base/dialogs/ConfirmDialog.h"
#include "src/ui/base/widgets/BoldSafe.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "ui_channelsSection.h"
#include "ChannelPermissionsPane.h"
#include "VoiceChannelEditor.h"
#include "ChannelModerationEditor.h"
#include "src/ui/sidebar/ModerationGlyphs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/DisplayPrefs.h"
#include "PrivateAccessBox.h"
#include "SubjectPicker.h"
#include "src/ui/sidebar/ChannelItemDelegate.h"
#include "src/ui/base/widgets/ElidedLabel.h"
#include "src/ui/channels/CreateChannelDialog.h"
#include "AdminUserModel.h"
#include "src/ui/sidebar/ChannelTreeView.h"
#include "src/ui/sidebar/UnreadBadge.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/pages/settings/SettingsCard.h"
#include "src/ui/base/PlainText.h"
#include "src/session/ClientSession.h"
#include <QButtonGroup>
#include <QDateTime>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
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
    /** @brief How wide the tree's card is at least, and at most beside the editor. */
    constexpr int kTreeCardWidth = 260;
    constexpr int kTreeCardMaxWidth = 320;

    /** @brief The longest name the server takes for a category or channel. */
    constexpr int kMaxName = 100;

    /** @brief The empty editor's icon. */
    constexpr int kEmptyIconSize = 32;

    /** @brief Marks a category or channel whose set keeps @everyone out, for the lock in the tree. */
    constexpr int kPrivateRole = Qt::UserRole + 40;
    constexpr int kReflexRole = Qt::UserRole + 41;   ///< Whether a reflex made the channel.

    /** @return The id the server gave a saved channel; 0 for a category, one not yet saved, or none. */
    quint64 savedChannelId(const QStandardItem* item) {
        if (!item || !item->parent()) return 0;

        const QString persistent = item->data(PersistentIdRole).toString();
        return persistent.startsWith(QLatin1String("temp-")) ? 0 : persistent.toULongLong();
    }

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

    /** @brief The channel tree's rows, with a small lock at the end of a private one. */
    class SettingsTreeDelegate : public ChannelItemDelegate {
    public:
        using ChannelItemDelegate::ChannelItemDelegate;

        /** @return The font of the REFLEX tag. */
        static QFont reflexTagFont(const QFont& base) {
            QFont tag = base;
            tag = synapsys::theme::textFont(synapsys::theme::Text::Badge, tag);
            tag.setBold(true);
            tag.setLetterSpacing(QFont::PercentageSpacing, 106);
            return tag;
        }

        static QString reflexTagWord() { return QCoreApplication::translate("ChannelsSection", "label.reflexTag").toUpper(); }

        void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override {
            ChannelItemDelegate::initStyleOption(option, index);

            // Room for the tag and the marks at the row's end: the name is cut short before them.
            if (!index.parent().isValid() || !index.data(kReflexRole).toBool() || !option->widget) return;
            const int tag = QFontMetrics(reflexTagFont(option->font)).horizontalAdvance(reflexTagWord()) + 10;
            QStyleOptionViewItem measured = *option;
            const QRect text = option->widget->style()->subElementRect(QStyle::SE_ItemViewItemText, &measured, option->widget);
            const int room = option->rect.right() - 10 - 18 - 18 - tag - 8 - text.left();
            option->text = option->fontMetrics.elidedText(option->text, Qt::ElideRight, std::max(0, room));
        }

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            ChannelItemDelegate::paint(painter, option, index);

            // Slow mode and a lock, before the padlock of a private one.
            const bool priv = index.data(kPrivateRole).toBool();
            const bool slow = index.data(ChannelSlowModeRole).toBool();
            const bool locked = index.data(ChannelLockedRole).toBool();
            const bool reflex = index.data(kReflexRole).toBool();

            // The REFLEX tag, as the board has it: a small outlined word at the row's end, before the marks.
            int taken = 0;
            if (reflex) {
                const QFont tag = reflexTagFont(option.font);
                const QString word = reflexTagWord();
                const QFontMetrics fm(tag);
                const int width = fm.horizontalAdvance(word) + 10;
                const int height = fm.height() + 2;
                QColor ink = option.palette.text().color();
                ink.setAlpha(150);
                const QRectF box(option.rect.right() - 10 - (priv ? 18 : 0) - width, option.rect.center().y() - height / 2.0, width, height);
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing, true);
                painter->setPen(QPen(ink, 1));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(box, 4, 4);
                painter->setFont(tag);
                painter->drawText(box, Qt::AlignCenter, word);
                painter->restore();
                taken = width + 6;
            }
            if (slow || locked) {
                QColor muted = option.palette.text().color();
                muted.setAlpha(150);
                const QColor danger = synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger"));
                const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
                synapsys::ui::paintModerationMarks(painter, option.rect.right() - 10 - (priv ? 18 : 0) - taken, option.rect.center().y(),
                                                   slow, locked, muted, danger.isValid() ? danger : muted, ratio);
            }
            if (!priv) return;

            // The lock of a private one.
            constexpr int kSize = 12;
            QColor ink = option.palette.text().color();
            ink.setAlpha(150);
            const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
            painter->drawPixmap(QPointF(option.rect.right() - 10 - kSize, option.rect.center().y() - kSize / 2.0 + 0.5),
                                synapsys::ui::iconPixmap(u"lock", kSize, ink, ratio));
        }
    };
}

QBoxLayout* ChannelsSection::panes() const {
    return ui->body;
}

void ChannelsSection::buildTreeCard() {
    using synapsys::ui::settingsButton;

    treeCard_ = new synapsys::ui::SettingsCard(this);
    treeCard_->setMinimumWidth(kTreeCardWidth);
    treeCard_->setMaximumWidth(kTreeCardMaxWidth);

    // New category and New channel, sharing the card's width; each as wide as its words at least.
    addCategory_ = settingsButton("primary", treeCard_);
    addCategory_->setObjectName(QStringLiteral("btnAddCategory"));
    addCategory_->setText(tr("label.addCategoryButton"));
    addChannel_ = settingsButton("secondary", treeCard_);
    addChannel_->setObjectName(QStringLiteral("btnAddChannel"));
    addChannel_->setText(tr("label.addChannelButton"));
    auto* make = new QHBoxLayout;
    make->setSpacing(8);
    for (QPushButton* button : { addCategory_, addChannel_ }) {
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        make->addWidget(button, 1);
    }
    treeCard_->addBlock(make, false)->layout()->setContentsMargins(10, 10, 10, 8);

    // The tree, taking whatever height the card has.
    tree_ = new ChannelTreeView(treeCard_);
    tree_->setObjectName(QStringLiteral("tree"));
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setSelectionMode(QAbstractItemView::NoSelection);
    tree_->setIndentation(0);
    tree_->setDropIndicatorShown(false);
    auto* list = new QVBoxLayout;
    list->addWidget(tree_);
    treeCard_->addBlock(list, false)->layout()->setContentsMargins(10, 0, 10, 0);

    // The order, as for roles: one place at a time, with the arrows at the card's foot.
    btnUp_ = new QToolButton(treeCard_);
    btnUp_->setObjectName("btnMoveUp");
    btnUp_->setText(QStringLiteral("▲"));
    btnUp_->setToolTip(tr("tooltip.moveChannelUp"));
    btnUp_->setAccessibleName(tr("tooltip.moveChannelUp"));

    btnDown_ = new QToolButton(treeCard_);
    btnDown_->setObjectName("btnMoveDown");
    btnDown_->setText(QStringLiteral("▼"));
    btnDown_->setToolTip(tr("tooltip.moveChannelDown"));
    btnDown_->setAccessibleName(tr("tooltip.moveChannelDown"));

    auto* order = new QHBoxLayout;
    order->setSpacing(6);
    order->addWidget(btnUp_);
    order->addWidget(btnDown_);
    order->addStretch(1);
    treeCard_->addBlock(order, false)->layout()->setContentsMargins(10, 8, 10, 0);
    treeCard_->addNote(tr("label.treeNote"))->setContentsMargins(12, 6, 12, 10);

    ui->body->insertWidget(0, treeCard_, 0);
}

void ChannelsSection::buildEditor() {
    using synapsys::ui::SettingsCard;

    // The rest of the section's column, which is held to two thirds of the page.
    ui->body->setStretchFactor(ui->itemPane, 1);

    // The title row: a channel's kind, the name, and the tabs as one switch on the right.
    itemGlyph_ = new QLabel(ui->itemPane);
    itemGlyph_->setFixedSize(18, 18);
    // Cut short where the pane is narrow, rather than keeping it wide.
    itemTitle_ = new ElidedLabel(ui->itemPane);
    itemTitle_->setObjectName(QStringLiteral("channelItemTitle"));

    tabs_ = new QWidget(ui->itemPane);
    tabs_->setObjectName(QStringLiteral("channelBarTabs"));
    tabs_->setAttribute(Qt::WA_StyledBackground, true);
    auto* tabRow = new QHBoxLayout(tabs_);
    tabRow->setContentsMargins(3, 3, 3, 3);
    tabRow->setSpacing(2);

    // Each as wide as its words are semibold, which they are once picked.
    tabOverview_ = new synapsys::ui::BoldSafe<QPushButton>(tr("tab.overview"), tabs_);
    tabPermissions_ = new synapsys::ui::BoldSafe<QPushButton>(tr("tab.permissions"), tabs_);
    tabVoice_ = new synapsys::ui::BoldSafe<QPushButton>(tr("tab.voice"), tabs_);
    auto* tabs = new QButtonGroup(this);
    for (QPushButton* tab : { tabOverview_, tabPermissions_, tabVoice_ }) {
        tab->setObjectName(QStringLiteral("channelItemTab"));
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        tabs->addButton(tab);
        tabRow->addWidget(tab);
    }
    tabOverview_->setChecked(true);

    ui->itemHeader->addWidget(itemGlyph_, 0, Qt::AlignVCenter);
    ui->itemHeader->addWidget(itemTitle_, 1, Qt::AlignVCenter);
    ui->itemHeader->addWidget(tabs_, 0, Qt::AlignVCenter);

    connect(tabOverview_, &QPushButton::clicked, this, [this] { onPermissionsTab_ = false; onVoiceTab_ = false; refreshPane(); });
    connect(tabPermissions_, &QPushButton::clicked, this, [this] { onPermissionsTab_ = true; onVoiceTab_ = false; refreshPane(); });
    connect(tabVoice_, &QPushButton::clicked, this, [this] { onPermissionsTab_ = false; onVoiceTab_ = true; refreshPane(); });

    // A voice channel's Voice tab: its sound and its rooms, kept apart from the tree's changes.
    auto* voiceScroll = new QScrollArea(ui->itemPages);
    voiceScroll->setObjectName(QStringLiteral("voiceChannelScroll"));
    voiceScroll->setFrameShape(QFrame::NoFrame);
    voiceScroll->setWidgetResizable(true);
    voice_ = new VoiceChannelEditor(voiceScroll);
    voiceScroll->setWidget(voice_);
    ui->itemPages->addWidget(voiceScroll);
    voicePage_ = voiceScroll;

    // Nothing picked: what the pane is for.
    ui->emptyIcon->setPixmap(synapsys::ui::themedIcon(u"channel-types/text").pixmap(kEmptyIconSize, kEmptyIconSize));
    ui->emptyLabel->setObjectName(QStringLiteral("settingsIntro"));

    auto* column = new synapsys::ui::SettingsColumn(ui->overviewPage);
    ui->overviewLayout->addWidget(column);

    // General: the name, renamed as it is typed, and the kind, which never changes.
    auto* general = new SettingsCard(column);
    general->setTitle(tr("label.generalCard"));
    nameEdit_ = new QLineEdit(general);
    nameEdit_->setObjectName(QStringLiteral("channelNameEdit"));
    nameEdit_->setMaxLength(kMaxName);
    general->addField(new QLabel(tr("label.itemName")), nameEdit_);
    overviewType_ = synapsys::ui::plainLabel(new QLabel(general));
    typeNote_ = new QLabel(tr("label.typeFixedNote"));
    general->addField(new QLabel(tr("label.itemType")), overviewType_, typeNote_);
    column->addCard(general);

    connect(nameEdit_, &QLineEdit::textEdited, this, &ChannelsSection::renameSelected);
    connect(nameEdit_, &QLineEdit::editingFinished, this, [this] {
        // Left empty, or with spaces around it: the field says the name the item has.
        const QStandardItem* item = currentItem();
        if (item && nameEdit_->text() != item->text()) nameEdit_->setText(item->text());
    });

    // Moderation: a saved channel's slow mode and lock.
    moderation_ = new ChannelModerationEditor(session_, column);
    column->addCard(moderation_);

    // The Danger zone: deleting it, once confirmed.
    dangerCard_ = new SettingsCard(column);
    dangerCard_->setTitle(tr("label.dangerZone"));
    dangerCard_->setDanger(true);
    delete_ = synapsys::ui::settingsButton("destructive", dangerCard_);
    delete_->setObjectName(QStringLiteral("btnDelete"));
    deleteRow_ = dangerCard_->addRow(delete_);
    column->addCard(dangerCard_);

    // One save bar for the whole editor, under whichever tab is shown.
    saveBar_ = new synapsys::ui::SaveBar(ui->itemPane);
    ui->itemPaneLayout->addWidget(saveBar_);

    // Its buttons by the names the old Save and Discard had, for whatever finds them so.
    saveBar_->saveButton()->setObjectName(QStringLiteral("btnSave"));
    for (QPushButton* button : saveBar_->findChildren<QPushButton*>())
        if (button != saveBar_->saveButton()) button->setObjectName(QStringLiteral("btnDiscard"));
}

ChannelsSection::ChannelsSection(QStandardItemModel *sourceModelPtr, synapsys::session::ClientSession* session,
                                 AdminUserModel* members, QWidget *parent)
    : SettingsSection(parent)
    , ui(new Ui::ChannelsSection)
    , sourceModel(sourceModelPtr)
    , session_(session)
    , members_(members) {
    ui->setupUi(this);

    // The tree's card first, beside it the selected item's editor.
    buildTreeCard();
    buildEditor();

    // A channel's slow mode and lock: what changes shows the save bar, and Save sends them.
    moderation_->setNameLookup([this](quint64 userId) {
        const AdminUserEntry* entry = members_ ? members_->entryFor(static_cast<qint64>(userId)) : nullptr;
        if (!entry) return QString();
        return entry->displayName.isEmpty() ? entry->username : entry->displayName;
    });
    connect(moderation_, &ChannelModerationEditor::changed, this, &ChannelsSection::updateSaveButtons);
    connect(moderation_, &ChannelModerationEditor::saveRequested, this, [this](const QByteArray& payload) {
        moderationSaving_ = true;
        updateSaveButtons();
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

        // Made private: who may still see it is picked next; only then is the user told if they are not among them.
        permissionsChanged(item, false);
        sightCheck_ = saw ? targetKey(item) : QString();
        openPicker(ChannelPermissionsPane::AddFor::Access, anchor);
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

    // Taken over once confirmed: the reflex then loses every right to the channel, for good.
    connect(permissionsPane_, &ChannelPermissionsPane::takeOverRequested, this, [this] {
        QStandardItem* item = currentItem();
        if (!item) return;
        const quint64 id = getItemIdString(item).toULongLong();
        if (id == 0 || !session_ || session_->reflexOfChannel(id) == 0) return;
        synapsys::ui::askToConfirm(this, tr("label.confirmTitle"), tr("messageBox.reflexTakeOver.body").arg(item->text()), [this, id] {
            emit takeOverRequested(id);
        });
    });

    connect(picker_, &SubjectPicker::picked, this, [this](const QVector<Overwrite>& picked) {
        using namespace synapsys::model;
        QStandardItem* item = currentItem();
        if (!item || targetKey(item) != pickerTarget_) return;

        // Allowed to see it, or required, whatever else their entry says.
        if (pickerFor_ != ChannelPermissionsPane::AddFor::Subjects) {
            const bool required = pickerFor_ == ChannelPermissionsPane::AddFor::Required;
            const bool saw = required && seesIt(item);
            for (const Overwrite& who : picked) {
                Overwrite entry = entryFor(appliedSet(item), who);
                if (required) {
                    entry.required = !who.member && !who.isEveryone();
                } else {
                    entry.allow |= ViewChannel;
                    entry.deny &= ~quint64(ViewChannel);
                }
                if (!putEntry(item, entry)) break;
            }
            permissionsChanged(item, saw);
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
    QAbstractItemDelegate* plain = tree_->itemDelegate();
    tree_->setItemDelegate(new SettingsTreeDelegate(tree_));
    delete plain;

    tree_->setModel(workingModel);
    // The row being edited is marked, whichever kind it is.
    tree_->setHighlightsCurrent(true);
    // A click picks a category to edit; a double-click folds it.
    tree_->setFoldsOnDoubleClick(true);
    tree_->setHeaderHidden(true);
    tree_->setIndentation(0);
    tree_->expandAll();
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setDragDropMode(QAbstractItemView::NoDragDrop);
    refreshLocks();

    connect(btnUp_, &QToolButton::clicked, this, [this] { step(true); });
    connect(btnDown_, &QToolButton::clicked, this, [this] { step(false); });

    connect(addCategory_, &QPushButton::clicked, this, &ChannelsSection::onAddCategory);
    connect(addChannel_,  &QPushButton::clicked, this, &ChannelsSection::onAddChannel);
    connect(delete_,      &QPushButton::clicked, this, &ChannelsSection::onDeleteSelected);

    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged,
            this, &ChannelsSection::onCurrentChanged);

    connect(saveBar_, &synapsys::ui::SaveBar::saveRequested, this, &ChannelsSection::save);
    connect(saveBar_, &synapsys::ui::SaveBar::discardRequested, this, &ChannelsSection::discard);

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
    tree_->expandAll();
    refreshLocks();

    if (QStandardItem* again = findItem(selected, selectedCategory)) tree_->setCurrentIndex(again->index());
    onCurrentChanged(tree_->currentIndex(), {});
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
    // Not while something is on its way: its answer is matched to what was sent.
    if (saving_ || moderationSaving_) return;

    // The moderation first: the tree's reload keeps edits it still has.
    moderation_->discard();
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    permissions_ = serverPermissions_;
    listed_.clear();
    reloadIfUnchanged();
}

void ChannelsSection::save() {
    if (saving_ || moderationSaving_) return;

    // The tree's batch first; a batch of nothing is refused, and would only
    // make the server send everyone the tree again: what changed may have
    // come to nothing.
    const QByteArray payload = hasMeaningfulChanges() ? buildBatchUpdatePayload() : QByteArray();
    if (payload.isEmpty() || QJsonDocument::fromJson(payload).object()["ops"].toArray().isEmpty()) {
        saveModeration();
        return;
    }

    // Nothing more is changed here until the server has answered; the
    // moderation goes once it has, so each answer is known for whose it is.
    moderationAfterBatch_ = moderation_->dirty();
    saving_ = true;
    setEnabled(false);
    updateSaveButtons();
    emit requestChannelUpdate(payload);
}

void ChannelsSection::saveModeration() {
    // Sent through saveRequested, which marks it on its way.
    moderation_->save();
}

void ChannelsSection::onSaveFailed() {
    if (moderationSaving_ && !saving_) {
        moderationSaving_ = false;
        moderation_->saved(false);
        return;
    }

    // Only an answer to a save made here: another admin's failed batch is not ours.
    if (!saving_) return;

    // The moderation waiting for it stays changed, to be saved again.
    moderationAfterBatch_ = false;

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

    synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("messageBox.channelSaveFailed.title"),
                             tr("messageBox.channelSaveFailed.body"));
}

bool ChannelsSection::selectItem(quint64 id, bool category) {
    QStandardItem* found = findItem(QString::number(id), category);
    if (!found) return false;

    if (found->parent()) tree_->expand(found->parent()->index());
    tree_->setCurrentIndex(found->index());
    tree_->scrollTo(found->index());
    return true;
}

void ChannelsSection::onConnectionEnded() {
    // A save of the moderation alone: the answer will not come.
    if (moderationSaving_ && !saving_) {
        moderationSaving_ = false;
        moderation_->saved(false);
        updateSaveButtons();
        return;
    }

    if (!saving_) return;

    // As after a refused batch: the server may have applied part of it, or none,
    // so what it has is shown once it is back, and the operations are let go.
    moderationAfterBatch_ = false;
    operations.clear();
    tempIdToItem.clear();
    layoutChanged_ = false;
    permissions_ = serverPermissions_;
    listed_.clear();
    saving_ = false;
    setEnabled(true);
    reloadIfUnchanged();
    updateSaveButtons();
}

bool ChannelsSection::hasUnsavedChanges() const {
    // The moderation on its way is not unsaved; what is changed in the tree meanwhile is.
    if (saving_) return false;
    return hasMeaningfulChanges() || (!moderationSaving_ && moderation_->dirty()) || voice_->dirty();
}

void ChannelsSection::updateSaveButtons() {
    saveBar_->setDirty(hasMeaningfulChanges() || moderation_->dirty());
    saveBar_->setSaveEnabled(!saving_ && !moderationSaving_);
}

ChannelsSection::~ChannelsSection() {
    // Nothing the pane, the picker, the moderation or the name field says reaches a section half taken down.
    permissionsPane_->disconnect(this);
    picker_->disconnect(this);
    moderation_->disconnect(this);
    nameEdit_->disconnect(this);
    ui->itemPane->removeEventFilter(this);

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

        tree_->expandAll();
        tree_->setCurrentIndex(catItem->index());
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
    QModelIndex idx = tree_->currentIndex();
    if (!idx.isValid() || idx.parent().isValid()) {
        synapsys::ui::showNotice(this, synapsys::ui::Notice::Info, tr("label.actionRequiredTitle"), tr("errorMsg.selectCategoryFirst"));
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

    // Private from the start, as the category's set says plus who is let in; unsaved until Save, as every change here.
    if (session_) {
        QVector<SubjectPicker::Candidate> roles;
        QVector<SubjectPicker::Candidate> members;
        synapsys::ui::accessCandidates(*session_, members_, {}, roles, members);
        const bool allowed = session_->can(synapsys::model::ManagePermissions)
                             && (grantableIn(workingModel->itemFromIndex(category)) & synapsys::model::ViewChannel);
        dialog->offerPrivate(allowed, roles, members, [this, category](const QVector<Overwrite>& access) {
            if (!session_ || !category.isValid()) return true;
            QVector<Overwrite> will = appliedSet(workingModel->itemFromIndex(category));
            for (const Overwrite& entry : synapsys::ui::privateEntries(will, access)) will = synapsys::model::withEntry(will, entry);
            const auto& user = session_->user();
            return synapsys::model::hasPermission(
                synapsys::model::channelPermissions(session_->roles(), user.roles(), session_->isOwner(),
                                                    static_cast<quint64>(user.userId()), will),
                synapsys::model::ViewChannel);
        });
    }

    connect(dialog, &QDialog::accepted, this, [this, dialog, category] {
        const QString name = dialog->name();
        if (name.isEmpty() || !category.isValid()) return;

        QStandardItem *catItem = workingModel->itemFromIndex(category);
        QString parentIdStr = getItemIdString(catItem);

        // Made private: the whole set is worked out first, and a channel that cannot be made private is not made at
        // all (one that was would stay open to everyone). A set names a bounded number of members.
        const QVector<Overwrite> entries = dialog->isPrivate()
            ? synapsys::ui::privateEntries(appliedSet(catItem), dialog->access()) : QVector<Overwrite>();
        if (dialog->isPrivate()) {
            QVector<Overwrite> will = appliedSet(catItem);
            for (const Overwrite& entry : entries) will = synapsys::model::withEntry(will, entry);
            const auto namedMembers = std::count_if(will.cbegin(), will.cend(), [](const Overwrite& w) { return w.member; });
            if (namedMembers > synapsys::model::kMaxMemberOverwrites) {
                synapsys::ui::showNotice(this, synapsys::ui::Notice::Info, tr("messageBox.tooManyMembers.title"),
                                         tr("messageBox.tooManyMembers.body").arg(synapsys::model::kMaxMemberOverwrites));
                return;
            }
        }

        QString tempId = "temp-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

        auto *chItem = new QStandardItem(name);
        chItem->setData(tempId, PersistentIdRole);
        chItem->setData(static_cast<int>(dialog->type()), ChannelTypeRole);
        catItem->appendRow(chItem);
        tempIdToItem[tempId] = chItem;

        addCreateChannelOp(tempId, parentIdStr, name, dialog->type());

        // Made private: its own copy of the category's set, with who is let in. @everyone's entry goes first.
        for (const Overwrite& entry : entries)
            if (!putEntry(chItem, entry)) break;

        // Made synced otherwise: it follows its category, private or not.
        refreshLocks();
        tree_->expand(category);
        tree_->setCurrentIndex(chItem->index());
        updateSaveButtons();
    });

    // It shows its own heading, as the board has it.
    synapsys::ui::Overlay::openSelfTitled(dialog, this);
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

void ChannelsSection::renameSelected(const QString& text) {
    QStandardItem* item = currentItem();
    if (!item || saving_ || !session_ || !session_->can(synapsys::model::ManageChannels)) return;

    // An empty name is never sent; the field keeps it only until it is left.
    const QString name = text.trimmed();
    if (name.isEmpty() || name == item->text()) return;

    item->setText(name);
    addUpdateOp(item, name);
    updateSaveButtons();
    refreshPane();
}

QString ChannelsSection::serverName(const QStandardItem* item) const {
    const QString key = getItemIdString(item);
    if (key.isEmpty() || isTempId(key)) return {};

    // As the server's tree has it: categories at the top, their channels one level down.
    const bool category = !item->parent();
    for (int c = 0; c < sourceModel->rowCount(); ++c) {
        const QStandardItem* cat = sourceModel->item(c);
        if (category) {
            if (getItemIdString(cat) == key) return cat->text();
            continue;
        }

        for (int r = 0; r < cat->rowCount(); ++r)
            if (getItemIdString(cat->child(r)) == key) return cat->child(r)->text();
    }
    return {};
}

void ChannelsSection::addUpdateOp(QStandardItem *item, const QString &newName) {
    QString idStr = getItemIdString(item);
    if (idStr.isEmpty()) return;

    // One made in this batch is made under its new name.
    if (isTempId(idStr)) {
        for (Operation& op : operations)
            if (op.tempId == idStr && (op.type == Operation::Type::CreateCategory || op.type == Operation::Type::CreateChannel))
                op.name = newName;
        return;
    }

    // One rename per item, the last name typed; none once it is back at the server's name.
    bool isCat = !item->parent();
    const auto type = isCat ? Operation::Type::UpdateCategory : Operation::Type::UpdateChannel;
    const uint64_t realId = idStr.toULongLong();
    operations.erase(std::remove_if(operations.begin(), operations.end(),
                                    [&](const Operation& op) { return op.type == type && op.id == realId; }),
                     operations.end());
    if (newName == serverName(item)) return;

    operations.emplace_back(
        type,
        QString{},
        realId,
        QString{},
        newName
    );
}

void ChannelsSection::onDeleteSelected() {
    QModelIndex idx = tree_->currentIndex();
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

void ChannelsSection::onCurrentChanged(const QModelIndex &current, const QModelIndex &previous) {
    using namespace synapsys::model;

    // The Voice tab's edits belong to their channel: moving to another asks
    // first, the selection staying where it was until the answer is yes.
    if (!revertingSelection_ && current.isValid() && previous.isValid() && voice_->dirty()
        && savedChannelId(workingModel->itemFromIndex(current)) != voice_->channel()) {
        const QPersistentModelIndex target(current);
        const QModelIndex back = previous;
        revertingSelection_ = true;
        tree_->setCurrentIndex(back);
        revertingSelection_ = false;

        synapsys::ui::askToConfirm(this, tr("messageBox.voiceUnsaved.title"), tr("messageBox.voiceUnsaved.body"), [this, target] {
            voice_->discard();
            if (target.isValid()) tree_->setCurrentIndex(QModelIndex(target));
        });
        return;
    }

    bool hasSel = current.isValid();
    bool isCat  = hasSel && !current.parent().isValid();
    const bool structure = session_ && session_->can(ManageChannels);

    addCategory_->setEnabled(structure);
    addChannel_->setEnabled(structure && isCat);
    nameEdit_->setEnabled(structure && hasSel);
    delete_->setEnabled(structure && hasSel);
    updateOrderButtons();
    updateSaveButtons();
    refreshPane();
}

bool ChannelsSection::stepTarget(bool up, QModelIndex& parent, int& row) const {
    const QModelIndex current = tree_->currentIndex();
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
    if (stepTarget(up, parent, row)) moveItem(tree_->currentIndex(), parent, row);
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
    const bool wasExpanded = tree_->isExpanded(index);

    // What applied to a channel before it changes category, to keep or compare.
    const QVector<Overwrite> applied = category ? QVector<Overwrite>() : appliedSet(item);

    // Taken and put back, the same item: its children, its data and every
    // pointer to it stay as they were.
    to->insertRow(row, from->takeRow(fromRow));
    if (category) tree_->setExpanded(item->index(), wasExpanded);
    else tree_->expand(to->index());
    tree_->setCurrentIndex(item->index());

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
    auto* box = new synapsys::ui::ConfirmDialog(QStringLiteral("moveSyncDialog"), tr("messageBox.moveSync.title"),
                                                tr("messageBox.moveSync.body").arg(channelName, categoryName),
                                                synapsys::ui::literalMnemonic(tr("button.syncWithCategoryNamed").arg(categoryName)),
                                                {}, false, tr("button.keepPermissions"));

    // Answered for the channel by its id, and only while it is still where it was moved to.
    connect(box, &QDialog::accepted, this, [this, key, categoryKey] {
        if (saving_) return;

        QStandardItem* channel = findItem(key, false);
        if (!channel || getItemIdString(channel->parent()) != categoryKey) return;

        const bool saw = seesIt(channel);
        permissions_.channels[key] = ChannelSet{};
        permissionsChanged(channel, saw);
    });
    synapsys::ui::Overlay::openSelfTitled(box, this);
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
        synapsys::ui::showNotice(this, synapsys::ui::Notice::Info, tr("messageBox.tooManyMembers.title"),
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
    if (set.synced && entry.empty() && !names(applied, entry)) return true;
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
    synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("messageBox.loseSight.title"),
                             tr("messageBox.loseSight.body").arg(item->text()));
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
    const QModelIndex index = tree_->currentIndex();
    return index.isValid() ? workingModel->itemFromIndex(index) : nullptr;
}

void ChannelsSection::refreshPane() {
    using namespace synapsys::model;
    QStandardItem* item = currentItem();

    itemGlyph_->setVisible(item && item->parent());
    tabs_->setVisible(item);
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

    // The name as the item has it, unless it is being typed there: a field
    // left empty for a moment, or with spaces around it, stays as typed.
    const QString key = targetKey(item);
    const QString typed = nameEdit_->text().trimmed();
    if (key != nameFor_ || !nameEdit_->hasFocus() || (!typed.isEmpty() && typed != item->text())) {
        nameFor_ = key;
        if (nameEdit_->text() != item->text()) nameEdit_->setText(item->text());
    }
    overviewType_->setText(category ? tr("label.typeCategory") : typeName(type));
    typeNote_->setVisible(!category);

    // Deleting it, for whoever may change the structure.
    dangerCard_->setVisible(session_ && session_->can(ManageChannels));
    deleteRow_->setText(category ? tr("label.deleteCategory") : tr("label.deleteChannel"),
                        category ? tr("label.deleteCategoryHint") : tr("label.deleteChannelHint"));
    delete_->setText(category ? tr("button.deleteCategory") : tr("button.deleteChannel"));

    // A saved channel's slow mode and lock; not a category's, nor one not yet saved. Edits on
    // the same channel are kept while the tree comes again.
    const quint64 channelId = savedChannelId(item);
    if (!(moderation_->channel() == channelId && moderation_->dirty())) moderation_->showFor(channelId);

    // The Voice tab: a saved voice channel's, for Manage Channels.
    const bool voiceTab = channelId != 0 && (type == ChannelType::Voice || type == ChannelType::Streaming) && session_
                          && session_->canIn(channelId, ManageChannels);
    tabVoice_->setVisible(voiceTab);
    if (voiceTab) voiceEditor()->setStreaming(type == ChannelType::Streaming);
    if (!voiceTab) onVoiceTab_ = false;

    tabOverview_->setChecked(!onPermissionsTab_ && !onVoiceTab_);
    tabPermissions_->setChecked(onPermissionsTab_);
    tabVoice_->setChecked(onVoiceTab_);
    if (onVoiceTab_) {
        ui->itemPages->setCurrentWidget(voicePage_);
        emit voiceTabShown(channelId);
        return;
    }
    if (!onPermissionsTab_) {
        ui->itemPages->setCurrentWidget(ui->overviewScroll);
        return;
    }

    // The Permissions: the set that applies, and everyone it names.
    ChannelPermissionsPane::View view;
    view.category = category;
    view.targetName = item->text();
    view.type = type;
    view.set = appliedSet(item);
    view.canEdit = session_ && session_->can(ManagePermissions) && !saving_;

    // A channel a reflex made keeps the permissions the reflex gave it: the server refuses edits until it is taken over.
    const quint64 itemId = getItemIdString(item).toULongLong();
    if (!category && itemId != 0 && session_ && session_->reflexOfChannel(itemId) != 0) {
        view.madeByReflex = true;
        view.canEdit = false;
        view.canTakeOver = session_->can(ManageChannels) && !saving_;
    }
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

    // Who may see it, in the same order: those the set allows View Channel; and the roles it requires.
    for (const auto& s : std::as_const(view.subjects)) {
        if (!s.who.isEveryone() && (entryFor(view.set, s.who).allow & ViewChannel)) view.access.append(s);
        if (entryFor(view.set, s.who).required) view.required.append(s);
    }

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
        const bool byReflex = session_->reflexOfChannel(item->data(PersistentIdRole).toString().toULongLong()) != 0;
        if (item->data(kReflexRole).toBool() != byReflex) item->setData(byReflex, kReflexRole);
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

void ChannelsSection::openPicker(ChannelPermissionsPane::AddFor to, const QRect& anchor) {
    using namespace synapsys::model;
    using AddFor = ChannelPermissionsPane::AddFor;
    QStandardItem* item = currentItem();
    if (!item || !session_) return;

    // Who is there already: allowed to see it, required, or listed on the left.
    const QVector<Overwrite> set = appliedSet(item);
    QVector<Overwrite> present;
    for (const Overwrite& w : set)
        if (to == AddFor::Subjects || (to == AddFor::Access ? (w.allow & ViewChannel) != 0 : w.required)) present.append(w);
    if (to == AddFor::Subjects) present += listed_.value(targetKey(item));

    QVector<SubjectPicker::Candidate> roles;
    QVector<SubjectPicker::Candidate> members;
    synapsys::ui::accessCandidates(*session_, members_, present, roles, members);
    if (to == AddFor::Required) members.clear();

    pickerFor_ = to;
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
            if (a.allow == b.allow && a.deny == b.deny && a.required == b.required) continue;

            // Requiring a role takes from everyone without it; no longer requiring it gives.
            const quint64 gives = (b.allow & ~a.allow) | (a.deny & ~b.deny) | (a.required && !b.required ? quint64(ViewChannel) : 0);
            const quint64 takes = (a.allow & ~b.allow) | (b.deny & ~a.deny) | (b.required && !a.required ? quint64(ViewChannel) : 0);
            int rank = takes == 0 ? 1 : gives == 0 ? 3 : 2;
            if (b.isEveryone() && rank == 1) rank = 0;
            if (b.isEveryone() && rank == 3) rank = 4;
            changes.append({ rank, b });
        }
        std::stable_sort(changes.begin(), changes.end(), [](const auto& x, const auto& y) { return x.first < y.first; });

        for (const auto& change : std::as_const(changes)) {
            const Overwrite& entry = change.second;
            Operation op(entry.empty() ? Operation::Type::ClearPermissions : Operation::Type::SetPermissions,
                         isTempId(key) ? key : QString{}, isTempId(key) ? 0 : key.toULongLong());
            op.category = category;
            op.entry = entry;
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

    // Deletes wait until the layout is in: a channel moved out of a category
    // that is deleted must be somewhere else by then, or it goes with it.
    std::vector<Operation> deletes;
    for (const auto &op : operations) {
        if (op.type == Operation::Type::DeleteCategory || op.type == Operation::Type::DeleteChannel) deletes.push_back(op);
        else if (op.type != Operation::Type::CreateCategory && op.type != Operation::Type::CreateChannel) ordered.push_back(op);
    }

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
            const QJsonObject entry = op.entry.toJson();
            const QString subject = op.entry.member ? QStringLiteral("userId") : QStringLiteral("roleId");
            for (auto it = entry.begin(); it != entry.end(); ++it)
                if (op.type == Operation::Type::SetPermissions || it.key() == subject) obj[it.key()] = it.value();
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
    // delete and any permission changes, so the server checks the moves against the sets the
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

    for (const auto &op : deletes) opsArray.append(toJson(op));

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

    // The moderation saved with it goes now.
    if (std::exchange(moderationAfterBatch_, false)) saveModeration();
}
