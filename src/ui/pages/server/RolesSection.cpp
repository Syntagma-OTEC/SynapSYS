#include "RolesSection.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"
#include "PermissionNames.h"

#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/components/models/AdminUserModel.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/SettingsCard.h"

#include <QApplication>
#include <QCoreApplication>
#include <QJsonArray>
#include <QColorDialog>
#include <QGridLayout>
#include <QScrollArea>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;

using synapsys::ui::SaveBar;
using synapsys::ui::SettingsCard;
using synapsys::ui::SettingsColumn;
using synapsys::ui::settingsButton;

namespace {
    constexpr int kRoleIdRole = Qt::UserRole + 1;

    /** @brief How wide the list card is beside the editor, at least; wider only when its buttons need it. */
    constexpr int kListWidth = 264;

    /** @brief The role list's least height. */
    constexpr int kListLeastHeight = 160;

    /** @brief Between the list and the editor, and between the editor's cards. */
    constexpr int kGap = 12;

    /** @brief Find a permission: as tall as a field, and no wider than this. */
    constexpr int kSearchHeight = 36;
    constexpr int kSearchWidth = 320;

    /** @brief The colour button's swatch. */
    constexpr int kSwatch = 14;

    /**
     * @brief A plain holder inside a card. The theme paints every bare widget, so it is marked to show the card through it.
     * @param parent Parent widget.
     * @return The holder.
     */
    QWidget* clearHolder(QWidget* parent) {
        auto* holder = new QWidget(parent);
        holder->setProperty("settingsBlock", true);
        return holder;
    }

    /**
     * @class RoleRowDelegate
     * @brief A role's row: its colour's dot, its name and how many hold it; a divider's: its name in small capitals and a line.
     *
     * The row's background, hovered and selected, is the theme's, as for any list.
     */
    class RoleRowDelegate : public QStyledItemDelegate {
    public:
        RoleRowDelegate(synapsys::session::ClientSession* session, const QHash<quint64, int>* counts, QObject* parent)
            : QStyledItemDelegate(parent), session_(session), counts_(counts) {}

        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            QStyleOptionViewItem row = option;
            initStyleOption(&row, index);
            row.text.clear();
            const QWidget* view = option.widget;
            (view ? view->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem, &row, p, view);

            const auto role = session_->role(index.data(kRoleIdRole).toString().toULongLong());
            if (!role) return;

            const auto& colors = synapsys::theme::ThemeColors::instance();
            const QRect r = option.rect.adjusted(10, 0, -10, 0);
            p->save();
            p->setRenderHint(QPainter::Antialiasing, true);

            if (role->divider) {
                QFont small = option.font;
                small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
                small.setWeight(QFont::DemiBold);
                small.setLetterSpacing(QFont::PercentageSpacing, 106);
                const QFontMetrics fm(small);

                const QString text = fm.elidedText(role->name.toUpper(), Qt::ElideRight, r.width() * 2 / 3);
                p->setFont(small);
                p->setPen(colors.color(QStringLiteral("text-muted")));
                p->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, text);

                const qreal y = r.center().y() + 0.5;
                p->setPen(QPen(colors.color(QStringLiteral("border")), 1));
                p->drawLine(QPointF(r.left() + fm.horizontalAdvance(text) + 8, y), QPointF(r.right(), y));
                p->restore();
                return;
            }

            // A role without a colour of its own shows the one names have.
            constexpr int kDot = 10;
            const QColor colour = role->color ? QColor::fromRgb(role->color) : colors.color(QStringLiteral("text-muted"));
            p->setPen(Qt::NoPen);
            p->setBrush(colour);
            p->drawEllipse(QRectF(r.left(), r.center().y() - kDot / 2.0 + 0.5, kDot, kDot));

            // How many hold it, muted at the right end, once the members are known; @everyone is everyone.
            QRect text(r.left() + kDot + 8, r.top(), r.width() - kDot - 8, r.height());
            if (!counts_->isEmpty()) {
                QFont small = option.font;
                small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
                const QFontMetrics fm(small);
                const QString count = role->isEveryone() ? QCoreApplication::translate("RolesSection", "label.everyoneCount")
                                                         : QString::number(counts_->value(role->id, 0));
                const int width = fm.horizontalAdvance(count);
                const bool picked = option.state & QStyle::State_Selected;

                p->setFont(small);
                p->setPen(colors.color(picked ? QStringLiteral("selected-text") : QStringLiteral("text-muted")));
                p->drawText(QRect(r.right() - width, r.top(), width, r.height()), Qt::AlignRight | Qt::AlignVCenter, count);
                text.setRight(r.right() - width - 8);
            }

            // A role that looks like a divider says so, in a small tag before the count.
            if (looksLikeDivider(*role)) {
                QFont small = option.font;
                small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
                const QFontMetrics fm(small);
                const QString tag = QCoreApplication::translate("RolesSection", "label.looksLikeDivider");
                const int width = fm.horizontalAdvance(tag) + 12;
                const QRectF pill(text.right() - width, r.center().y() - 9 + 0.5, width, 18);

                QColor fill = colors.color(QStringLiteral("status-idle"));
                fill.setAlpha(40);
                p->setBrush(fill);
                p->drawRoundedRect(pill, 9, 9);
                p->setFont(small);
                p->setPen(colors.color(QStringLiteral("status-idle")));
                p->drawText(pill, Qt::AlignCenter, tag);
                text.setRight(int(pill.left()) - 6);
            }

            p->setFont(option.font);
            p->setPen(role->color ? colour : option.palette.text().color());
            p->drawText(text, Qt::AlignLeft | Qt::AlignVCenter, option.fontMetrics.elidedText(role->name, Qt::ElideRight, text.width()));
            p->restore();
        }

    private:
        synapsys::session::ClientSession* session_;

        /** @brief How many members hold each role; empty while the members are not known. */
        const QHash<quint64, int>* counts_;
    };
}

RolesSection::RolesSection(synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), session_(session)
{
    setObjectName("rolesSection");
    setMinimumHeight(480);

    // The list beside the editor; the page puts one under the other when the window is narrow.
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(kGap);
    root->addWidget(buildListPane(), 0);
    root->addWidget(buildEditorPane(), 1);

    connect(session_, &synapsys::session::ClientSession::rolesChanged, this, &RolesSection::reload);
    connect(session_, &synapsys::session::ClientSession::permissionsChanged, this, &RolesSection::updateControls);

    reload();
}

QWidget* RolesSection::buildListPane() {
    listCard_ = new SettingsCard(this);
    listCard_->setMinimumWidth(kListWidth);

    // New role and New divider side by side, sharing the card's width, never narrower than their words.
    auto* newRow = new QHBoxLayout;
    newRow->setSpacing(8);
    btnCreate_ = settingsButton("primary", listCard_);
    btnCreate_->setText(tr("dialog.roles.create.button"));
    btnDivider_ = settingsButton("secondary", listCard_);
    btnDivider_->setText(tr("dialog.roles.createDivider.button"));
    btnDivider_->setToolTip(tr("tooltip.createDivider"));
    for (QPushButton* button : { btnCreate_, btnDivider_ }) {
        button->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
        newRow->addWidget(button, 1);
    }
    listCard_->addBlock(newRow, false)->layout()->setContentsMargins(10, 10, 10, 6);

    connect(btnCreate_, &QPushButton::clicked, this, [this] { create(false); });
    connect(btnDivider_, &QPushButton::clicked, this, [this] { create(true); });

    // The roles, highest first, taking the card's height.
    list_ = new QListWidget(listCard_);
    list_->setObjectName("rolesList");
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setItemDelegate(new RoleRowDelegate(session_, &memberCounts_, list_));
    // A few rows at least, when the list stands over the editor in a narrow window.
    list_->setMinimumHeight(kListLeastHeight);
    auto* rows = new QVBoxLayout;
    rows->addWidget(list_);
    listCard_->addBlock(rows, false)->layout()->setContentsMargins(6, 0, 6, 6);

    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* current, QListWidgetItem*) {
        if (dirty_ && current && current->data(kRoleIdRole).toULongLong() != selectedId_) {
            // Leaving edits behind is a choice, not an accident: the selection
            // stays until the answer is yes, and then moves.
            const quint64 wanted = current->data(kRoleIdRole).toULongLong();
            {
                QSignalBlocker hold(list_);
                for (int i = 0; i < list_->count(); ++i)
                    if (list_->item(i)->data(kRoleIdRole).toULongLong() == selectedId_) {
                        list_->setCurrentRow(i);
                        break;
                    }
            }

            synapsys::ui::askToConfirm(this, tr("messageBox.discardChanges.title"), tr("messageBox.discardChanges.body"),
                                       [this, wanted] {
                dirty_ = false;
                for (int i = 0; i < list_->count(); ++i)
                    if (list_->item(i)->data(kRoleIdRole).toULongLong() == wanted) {
                        list_->setCurrentRow(i);
                        break;
                    }
            });
            return;
        }

        selectedId_ = current ? current->data(kRoleIdRole).toULongLong() : 0;
        showSelected();
    });

    // At the foot: the picked role one place up or down, then what the order means.
    auto* order = new QHBoxLayout;
    order->setSpacing(4);
    btnUp_ = new QToolButton(listCard_);
    btnUp_->setText(QStringLiteral("▲"));
    btnUp_->setToolTip(tr("tooltip.moveRoleUp"));
    btnUp_->setAccessibleName(tr("tooltip.moveRoleUp"));
    btnDown_ = new QToolButton(listCard_);
    btnDown_->setText(QStringLiteral("▼"));
    btnDown_->setToolTip(tr("tooltip.moveRoleDown"));
    btnDown_->setAccessibleName(tr("tooltip.moveRoleDown"));

    order->addWidget(btnUp_);
    order->addWidget(btnDown_);
    order->addStretch(1);
    listCard_->addBlock(order)->layout()->setContentsMargins(10, 6, 10, 0);
    listCard_->addNote(tr("label.rolesListNote"));

    connect(btnUp_, &QToolButton::clicked, this, [this] { move(true); });
    connect(btnDown_, &QToolButton::clicked, this, [this] { move(false); });

    return listCard_;
}

bool RolesSection::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonRelease) {
        // A click on a permission's name or hint flips its switch, as one on the switch does.
        const auto words = permissionWords_.constFind(watched);
        if (words != permissionWords_.constEnd() && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            if ((*words)->isEnabled()) (*words)->click();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void RolesSection::placePermissions() {
    // Only what matches Find a permission, closed up, so a search leaves no holes.
    for (const PermissionGroup& group : std::as_const(permissionGroups_)) {
        for (const PermissionEntry& entry : group.entries) group.grid->removeWidget(entry.widget);

        int n = 0;
        for (const PermissionEntry& entry : group.entries) {
            if (!entry.matches) continue;
            group.grid->addWidget(entry.widget, n++, 0);
        }
        group.grid->setColumnStretch(0, 1);
    }
}

void RolesSection::filterPermissions() {
    const QString query = search_->text().trimmed();
    const auto role = selected();
    const bool permissions = role && !role->divider;

    int shown = 0;
    for (PermissionGroup& group : permissionGroups_) {
        int inGroup = 0;
        for (PermissionEntry& entry : group.entries) {
            entry.matches = query.isEmpty() || entry.name->text().contains(query, Qt::CaseInsensitive)
                            || entry.hint->text().contains(query, Qt::CaseInsensitive);
            entry.widget->setVisible(entry.matches);
            if (entry.matches) ++inGroup;
        }

        // A card none of whose permissions match goes until the search changes.
        group.card->setVisible(permissions && inGroup > 0);
        shown += inGroup;
    }

    noMatchRow_->setText(tr("label.noPermissionMatch").arg(query));
    noMatchCard_->setVisible(permissions && shown == 0);
    placePermissions();
}

QWidget* RolesSection::buildEditorPane() {
    auto* pane = new QWidget(this);
    pane->setObjectName("roleEditor");
    pane->setAttribute(Qt::WA_StyledBackground, true);

    auto* v = new QVBoxLayout(pane);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kGap);

    // Find a permission: narrows the permission cards to what it names or says.
    search_ = new QLineEdit(pane);
    search_->setObjectName("navSearch");
    search_->setFixedHeight(kSearchHeight);
    search_->setMaximumWidth(kSearchWidth);
    search_->setMaxLength(64);
    search_->setClearButtonEnabled(true);
    search_->setPlaceholderText(tr("placeholder.findPermission"));
    search_->setAccessibleName(tr("placeholder.findPermission"));
    search_->addAction(synapsys::ui::themedIcon(u"search"), QLineEdit::LeadingPosition);
    connect(search_, &QLineEdit::textChanged, this, &RolesSection::filterPermissions);
    v->addWidget(search_);

    readOnly_ = new QLabel(pane);
    readOnly_->setObjectName("memberNote");
    readOnly_->setWordWrap(true);
    v->addWidget(readOnly_);

    // Scrolled when the window is short, so its permissions keep their size instead of being squeezed.
    editorScroll_ = new QScrollArea(pane);
    editorScroll_->setObjectName(QStringLiteral("sidePanelScroll"));
    editorScroll_->setWidgetResizable(true);
    editorScroll_->setFrameShape(QFrame::NoFrame);
    editorScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* column = new SettingsColumn(editorScroll_);
    column->setObjectName(QStringLiteral("sidePanelInner"));

    // A role whose name is mostly lines, and that gives nothing, is offered as a divider.
    suggestion_ = new SettingsCard(column);
    suggestion_->setTitle(tr("label.dividerSuggestionTitle"));
    auto* offer = new QHBoxLayout;
    offer->setSpacing(12);
    suggestionText_ = synapsys::ui::plainLabel(new QLabel(suggestion_));
    suggestionText_->setObjectName("settingsRowHint");
    suggestionText_->setWordWrap(true);
    offer->addWidget(suggestionText_, 1);

    auto* turn = settingsButton("secondary", suggestion_);
    turn->setText(tr("button.turnIntoDivider"));
    offer->addWidget(turn, 0, Qt::AlignVCenter);
    connect(turn, &QPushButton::clicked, this, &RolesSection::turnIntoDivider);
    suggestion_->addBlock(offer);
    suggestion_->addWrappingRow(offer);
    column->addCard(suggestion_);

    buildIdentityCard();
    column->addCard(identityCard_);

    // How the divider heads its roles on a member card, under its name.
    dividerCard_ = new SettingsCard(column);
    dividerCard_->setTitle(tr("label.dividerOnCardsTitle"));
    dividerPreview_ = new QFrame(dividerCard_);
    dividerPreview_->setObjectName("dividerPreview");
    auto* preview = new QVBoxLayout(dividerPreview_);
    preview->setContentsMargins(12, 10, 12, 12);
    preview->setSpacing(8);
    auto* previewBlock = new QVBoxLayout;
    previewBlock->addWidget(dividerPreview_);
    dividerCard_->addBlock(previewBlock)->layout()->setContentsMargins(16, 12, 16, 16);
    column->addCard(dividerCard_);

    // One card per kind of permission. Content: what a channel holds besides messages, Create beside Manage.
    permissionGroups_ = { buildPermissionGroup(tr("label.serverPermissions"), tr("label.serverPermissionsNote")),
                          buildPermissionGroup(tr("label.channelPermissions"), tr("label.channelPermissionsNote")),
                          buildPermissionGroup(tr("label.contentPermissions"), tr("label.contentPermissionsNote")),
                          buildPermissionGroup(tr("label.callPermissions"), tr("label.callPermissionsNote")) };
    for (Permission p : allPermissions()) {
        const int group = (kCallPermissions & p) ? 3 : (kContentPermissions & p) ? 2 : (kChannelPermissions & p) ? 1 : 0;
        PermissionEntry entry = buildPermissionEntry(p, permissionGroups_[group].card);
        permissionBoxes_.insert(p, entry.box);
        permissionGroups_[group].entries.append(entry);
    }
    for (const PermissionGroup& group : std::as_const(permissionGroups_)) column->addCard(group.card);

    // Nothing matches what was typed: say so, and offer the way back.
    noMatchCard_ = new SettingsCard(column);
    auto* clear = settingsButton("secondary", noMatchCard_);
    clear->setText(tr("button.clearSearch"));
    noMatchRow_ = noMatchCard_->addRow(clear);
    noMatchRow_->nameLabel()->setTextFormat(Qt::PlainText);
    connect(clear, &QPushButton::clicked, search_, &QLineEdit::clear);
    column->addCard(noMatchCard_);

    // The Danger zone, last: deleting the role, after asking.
    dangerCard_ = new SettingsCard(column);
    dangerCard_->setDanger(true);
    dangerCard_->setTitle(tr("label.dangerZone"));
    btnDelete_ = settingsButton("destructive", dangerCard_);
    deleteRow_ = dangerCard_->addRow(btnDelete_);
    connect(btnDelete_, &QPushButton::clicked, this, &RolesSection::removeSelected);
    column->addCard(dangerCard_);

    // One under another, each switch at the row's right end.
    placePermissions();

    editorScroll_->setWidget(column);
    v->addWidget(editorScroll_, 1);

    // Saving: one bar under the editor, shown while the role differs from what is saved.
    saveBar_ = new SaveBar(pane);
    v->addWidget(saveBar_);
    connect(saveBar_, &SaveBar::saveRequested, this, &RolesSection::save);
    connect(saveBar_, &SaveBar::discardRequested, this, &RolesSection::showSelected);

    return pane;
}

void RolesSection::buildIdentityCard() {
    identityCard_ = new SettingsCard(this);

    // The heading is the role's name, which whoever made it chose: plain text, wrapped when long.
    identityTitle_ = identityCard_->findChild<QLabel*>(QStringLiteral("settingsCardTitle"));
    identityTitle_->setTextFormat(Qt::PlainText);
    identityTitle_->setWordWrap(true);

    // Name, then Color beside it.
    auto* field = clearHolder(identityCard_);
    auto* line = new QHBoxLayout(field);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(12);

    name_ = new QLineEdit(field);
    name_->setMaxLength(kRoleNameMaxLength);
    line->addWidget(name_, 1);

    colorLabel_ = new QLabel(tr("label.roleColor"), field);
    colorLabel_->setObjectName("settingsFieldName");
    colorButton_ = settingsButton("secondary", field);
    colorButton_->setIconSize(QSize(kSwatch, kSwatch));
    colorLabel_->setBuddy(colorButton_);
    line->addWidget(colorLabel_);
    line->addWidget(colorButton_);
    identityCard_->addField(new QLabel(tr("label.roleName")), field);

    hoist_ = new ToggleSwitch(identityCard_);
    hoistRow_ = identityCard_->addRow(hoist_, tr("label.roleHoist"), tr("label.roleHoistHint"));
    mentionable_ = new ToggleSwitch(identityCard_);
    mentionableRow_ = identityCard_->addRow(mentionable_, tr("label.roleMentionable"));

    // Members may pick it in a Roles channel: only while it allows everyday things alone.
    pickable_ = new ToggleSwitch(identityCard_);
    pickableRow_ = identityCard_->addRow(pickable_, tr("label.rolePickable"), tr("label.rolePickableHint"));
    pickableWhy_ = identityCard_->addNote(QString());
    pickableWhy_->setObjectName(QStringLiteral("rolePickableWhy"));
    pickableWhy_->setContentsMargins(0, 0, 0, 0);

    // What a divider is, in place of the switches a divider has not.
    dividerAbout_ = identityCard_->addNote(tr("label.dividerAbout"));

    connect(name_, &QLineEdit::textEdited, this, &RolesSection::refreshDirty);
    connect(name_, &QLineEdit::textEdited, this, [this] {
        if (const auto role = selected(); role && role->divider) fillDividerPreview();
    });
    connect(hoist_, &QAbstractButton::toggled, this, &RolesSection::refreshDirty);
    connect(mentionable_, &QAbstractButton::toggled, this, &RolesSection::refreshDirty);
    connect(pickable_, &QAbstractButton::toggled, this, &RolesSection::refreshDirty);
    connect(colorButton_, &QPushButton::clicked, this, [this] {
        auto* picker = new QColorDialog(color_ ? QColor::fromRgb(color_) : Qt::white);
        picker->setWindowTitle(tr("dialog.roleColor.title"));

        // Picked for the role it was opened on; another one selected since keeps its own.
        const quint64 role = selectedId_;
        connect(picker, &QColorDialog::colorSelected, this, [this, role](const QColor& picked) {
            if (!picked.isValid() || role != selectedId_) return;

            color_ = static_cast<quint32>(picked.rgb()) & 0xFFFFFF;
            paintColorButton();
            refreshDirty();
        });
        synapsys::ui::Overlay::open(picker, this);
    });
}

RolesSection::PermissionGroup RolesSection::buildPermissionGroup(const QString& title, const QString& note) {
    PermissionGroup group;
    group.card = new SettingsCard(this);
    group.card->setTitle(title, note);

    group.grid = new QGridLayout;
    group.grid->setHorizontalSpacing(20);
    group.grid->setVerticalSpacing(12);
    group.card->addBlock(group.grid);
    group.grid->setContentsMargins(16, 12, 16, 16);
    return group;
}

RolesSection::PermissionEntry RolesSection::buildPermissionEntry(Permission p, QWidget* parent) {
    PermissionEntry entry;
    entry.bit = p;
    entry.widget = clearHolder(parent);

    auto* row = new QHBoxLayout(entry.widget);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(16);

    // Its name over one line on what it allows; a click on either flips the switch.
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    entry.name = new QLabel(synapsys::ui::permissionLabel(p), entry.widget);
    entry.name->setObjectName("settingsRowName");
    entry.name->setWordWrap(true);
    entry.hint = new QLabel(synapsys::ui::permissionHint(p), entry.widget);
    entry.hint->setObjectName("settingsRowHint");
    entry.hint->setWordWrap(true);
    words->addWidget(entry.name);
    words->addWidget(entry.hint);
    row->addLayout(words, 1);

    // The switch at the right end, as on a reflex.
    entry.box = new ToggleSwitch(entry.widget);
    entry.box->setAccessibleName(synapsys::ui::permissionLabel(p));
    entry.box->setAccessibleDescription(synapsys::ui::permissionHint(p));
    row->addWidget(entry.box, 0, Qt::AlignVCenter);

    for (QLabel* label : { entry.name, entry.hint }) {
        permissionWords_.insert(label, entry.box);
        label->installEventFilter(this);
    }
    connect(entry.box, &QAbstractButton::toggled, this, &RolesSection::refreshDirty);
    return entry;
}

std::optional<RoleDef> RolesSection::selected() const {
    return selectedId_ ? session_->role(selectedId_) : std::nullopt;
}

void RolesSection::reload() {
    QVector<RoleDef> roles = session_->roles();
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    QSignalBlocker hold(list_);
    list_->clear();
    int selectRow = -1;
    // The theme pads list rows in QSS, which the default delegate does not
    // count in its size hint, so the height is set here or the rows overlap.
    const int rowHeight = list_->fontMetrics().height() + 14;

    for (const RoleDef& r : roles) {
        auto* item = new QListWidgetItem(r.name, list_);
        item->setData(kRoleIdRole, QString::number(r.id));
        item->setSizeHint(QSize(0, rowHeight));
        if (!session_->canManage(r) && !r.isEveryone()) item->setToolTip(tr("reason.roleAboveYou"));
        if (r.id == selectedId_) selectRow = list_->count() - 1;
    }

    // A broadcast comes whenever anyone changes any role. Edits in progress
    // on a role that is still there stay in the editor, unsaved, instead of
    // being replaced by what the server sent; only the list around them is new.
    if (dirty_ && selectRow >= 0) {
        list_->setCurrentRow(selectRow);
        hold.unblock();
        updateControls();
        return;
    }
    hold.unblock();

    if (selectRow < 0 && list_->count() > 0) selectRow = 0;
    dirty_ = false;
    if (selectRow >= 0) list_->setCurrentRow(selectRow);
    else { selectedId_ = 0; showSelected(); }
}

void RolesSection::setMembers(const AdminUserModel* members) {
    if (members_) disconnect(members_, nullptr, this, nullptr);
    if (members_ && recountTimer_) disconnect(members_, nullptr, recountTimer_, nullptr);
    members_ = members;

    // Counted again whenever someone joins, leaves, or gets or loses a role:
    // once for all of a burst, as every changed member is a signal of its own.
    if (members_) {
        if (!recountTimer_) {
            recountTimer_ = new QTimer(this);
            recountTimer_->setSingleShot(true);
            recountTimer_->setInterval(0);
            connect(recountTimer_, &QTimer::timeout, this, &RolesSection::recountMembers);
        }

        const auto later = [timer = recountTimer_] { timer->start(); };
        connect(members_, &QAbstractItemModel::modelReset, recountTimer_, later);
        connect(members_, &QAbstractItemModel::layoutChanged, recountTimer_, later);
        connect(members_, &QAbstractItemModel::rowsInserted, recountTimer_, later);
        connect(members_, &QAbstractItemModel::rowsRemoved, recountTimer_, later);
        connect(members_, &QAbstractItemModel::dataChanged, recountTimer_, later);
    }
    recountMembers();
}

void RolesSection::recountMembers() {
    memberCounts_.clear();

    // Members who can still come in; a banned account holds its roles but is not counted.
    if (members_) {
        int everyone = 0;
        for (int row = 0; row < members_->rowCount(); ++row) {
            const AdminUserEntry* member = members_->entryAt(row);
            if (!member || member->banned) continue;

            ++everyone;
            for (quint64 role : member->roles) ++memberCounts_[role];
        }
        memberCounts_.insert(kEveryoneRoleId, everyone);
    }
    list_->viewport()->update();
}

void RolesSection::paintColorButton() {
    if (color_ == 0) {
        colorButton_->setIcon(QIcon());
        colorButton_->setText(tr("label.noColor"));
        return;
    }

    // A swatch of the colour beside its hex code.
    const QColor c = QColor::fromRgb(color_);
    const qreal ratio = colorButton_->devicePixelRatioF();
    QPixmap swatch(QSize(kSwatch, kSwatch) * ratio);
    swatch.setDevicePixelRatio(ratio);
    swatch.fill(Qt::transparent);
    {
        QPainter painter(&swatch);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(c);
        painter.drawRoundedRect(QRectF(0, 0, kSwatch, kSwatch), 4, 4);
    }
    colorButton_->setIcon(QIcon(swatch));
    colorButton_->setText(c.name().toUpper());
}

void RolesSection::showSelected() {
    const auto role = selected();
    filling_ = true;
    dirty_ = false;

    editorScroll_->setVisible(role.has_value());
    search_->setVisible(role && !role->divider);
    if (role) {
        // The heading names the role as saved; a divider says it is one.
        identityCard_->setTitle(role->name);
        name_->setText(role->name);
        color_ = role->color;
        paintColorButton();
        hoist_->setChecked(role->hoist);
        mentionable_->setChecked(role->mentionable);
        pickable_->setChecked(role->selfAssignable);
        for (auto it = permissionBoxes_.constBegin(); it != permissionBoxes_.constEnd(); ++it)
            it.value()->setChecked((role->permissions & it.key()) != 0);

        // A divider is a name and a place: nothing else of a role's shows.
        const bool divider = role->divider;
        colorLabel_->setVisible(!divider);
        colorButton_->setVisible(!divider);
        hoistRow_->setVisible(!divider);
        mentionableRow_->setVisible(!divider);
        pickableRow_->setVisible(!divider && !role->isBuiltin());
        dividerAbout_->setVisible(divider);
        dividerCard_->setVisible(divider);
        if (divider) fillDividerPreview();

        btnDelete_->setText(divider ? tr("button.deleteDivider") : tr("button.deleteRole"));
        deleteRow_->setText(divider ? tr("label.deleteDividerRow") : tr("label.deleteRoleRow"),
                            divider ? tr("label.deleteDividerHint") : tr("label.deleteRoleHint"));
        suggestionText_->setText(tr("label.dividerSuggestion").arg(role->name, dividerNameFrom(role->name)));
    }

    // The permission cards, as far as Find a permission lets them show.
    filterPermissions();

    filling_ = false;
    updateControls();
}

void RolesSection::fillDividerPreview() {
    QLayout* preview = dividerPreview_->layout();
    while (QLayoutItem* item = preview->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    const auto divider = selected();
    if (!divider) return;

    // The roles under it, down to the next divider, as a card shows them.
    QVector<RoleDef> roles = session_->roles();
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    auto* flow = new QWidget(dividerPreview_);
    flow->setObjectName("memberCardPills");
    new FlowLayout(flow, 6);

    bool under = false;
    int count = 0;
    for (const RoleDef& r : roles) {
        if (r.id == divider->id) { under = true; continue; }
        if (!under) continue;
        if (r.divider || r.isEveryone()) break;

        flow->layout()->addWidget(new RolePill(r.name, r.color ? QColor::fromRgb(r.color) : QColor(), nullptr, flow));
        ++count;
    }

    // The name being typed, as it will show; the card's heading says where.
    preview->addWidget(RolePill::dividerHeading(name_->text().trimmed().isEmpty() ? divider->name : name_->text().trimmed(),
                                                dividerPreview_));
    if (count > 0) {
        preview->addWidget(flow);
    } else {
        delete flow;
        auto* none = new QLabel(tr("label.dividerNothingUnder"), dividerPreview_);
        none->setObjectName("memberNote");
        none->setWordWrap(true);
        preview->addWidget(none);
    }
}

void RolesSection::updateControls() {
    const auto role = selected();
    const bool mayManage = session_->can(ManageRoles);
    // The owner role is fixed for everyone but its holder, who may name and colour it.
    const bool ownerOwn = role && role->isOwner() && session_->isOwner();
    const bool editable = role && ((mayManage && (role->isEveryone() || session_->canManage(*role))) || ownerOwn);
    const quint64 mine = session_->serverPermissions();

    if (!role) readOnly_->setText(tr("label.selectRole"));
    else if (ownerOwn) readOnly_->setText(tr("label.ownerRoleNoteOwner"));
    else if (role->isOwner()) readOnly_->setText(tr("label.ownerRoleNote"));
    else if (role->isEveryone()) readOnly_->setText(tr("label.everyoneRoleNote"));
    else if (!mayManage) readOnly_->setText(tr("reason.noPermission"));
    else if (!editable) readOnly_->setText(tr("reason.roleAboveYou"));
    else readOnly_->setText(QString());
    readOnly_->setVisible(!readOnly_->text().isEmpty());

    // @everyone has no name, colour or place of its own to change.
    const bool identity = editable && role && !role->isEveryone();
    suggestion_->setVisible(identity && looksLikeDivider(*role));
    name_->setEnabled(identity);
    colorLabel_->setEnabled(identity);
    colorButton_->setEnabled(identity);
    hoistRow_->setEnabled(identity && !ownerOwn);
    mentionableRow_->setEnabled(identity && !ownerOwn);

    // Only a role that allows everyday things may be one members pick; one given more stops being one, as on the server.
    const quint64 stronger = role ? editedPermissions() & ~kEverydayPermissions : 0;
    const bool picks = role && !role->divider && !role->isBuiltin();
    if (stronger != 0 && pickable_->isChecked()) {
        const QSignalBlocker quiet(pickable_);
        pickable_->setChecked(false);
    }
    pickableRow_->setEnabled(identity && !ownerOwn && stronger == 0);
    pickableWhy_->setText(stronger != 0 ? tr("label.rolePickableWhyNot").arg(synapsys::ui::permissionList(stronger)) : QString());
    pickableWhy_->setVisible(picks && stronger != 0);

    for (const PermissionGroup& group : std::as_const(permissionGroups_))
        for (const PermissionEntry& entry : group.entries) {
            const quint64 bit = entry.bit;
            bool allowed = editable && !ownerOwn;
            // Only what the actor holds can be handed out; what the role already
            // has may stay or go either way.
            if (allowed && !(mine & bit) && !hasPermission(mine, Administrator) && !(role->permissions & bit)) allowed = false;
            if (allowed && role->isEveryone() && (kNeverOnEveryone & bit)) allowed = false;
            entry.box->setEnabled(allowed);
            entry.name->setEnabled(allowed);
            entry.hint->setEnabled(allowed);
        }

    // The bar while something differs; Save changes only for a role this account may change, with a name.
    saveBar_->setDirty(dirty_);
    saveBar_->setSaveEnabled(editable && !name_->text().trimmed().isEmpty());
    btnCreate_->setEnabled(mayManage);
    btnDivider_->setEnabled(mayManage);

    // The Danger zone only for a role that can go: never the owner role or @everyone.
    dangerCard_->setVisible(identity && !role->isOwner());

    if (ownerOwn) {
        btnUp_->setEnabled(false);
        btnDown_->setEnabled(false);
        return;
    }

    // Reordering swaps with the neighbour, so both have to be within reach.
    const int row = list_->currentRow();
    auto manageableAt = [this](int r) {
        if (r < 0 || r >= list_->count()) return false;
        const auto other = session_->role(list_->item(r)->data(kRoleIdRole).toULongLong());
        return other && !other->isEveryone() && session_->canManage(*other);
    };

    btnUp_->setEnabled(identity && manageableAt(row) && manageableAt(row - 1));
    btnDown_->setEnabled(identity && manageableAt(row) && manageableAt(row + 1));
}

void RolesSection::refreshDirty() {
    if (filling_) return;

    // Changed only while something differs from the role as last saved: undoing an edit by hand clears it.
    const auto role = selected();
    dirty_ = role && (name_->text().trimmed() != role->name || color_ != role->color
                      || hoist_->isChecked() != role->hoist || mentionable_->isChecked() != role->mentionable
                      || pickable_->isChecked() != role->selfAssignable || editedPermissions() != role->permissions);
    updateControls();
}

quint64 RolesSection::editedPermissions() const {
    quint64 perms = 0;
    for (auto it = permissionBoxes_.constBegin(); it != permissionBoxes_.constEnd(); ++it)
        if (it.value()->isChecked()) perms |= it.key();
    return perms;
}

void RolesSection::save() {
    const auto role = selected();
    if (!role) return;

    QJsonObject body;
    body["action"] = QStringLiteral("update");
    body["roleId"] = QString::number(role->id);

    if (role->isOwner()) {
        // Only what the server lets change on it.
        body["name"] = name_->text().trimmed();
        body["color"] = static_cast<qint64>(color_);
        emit requestRoleManage(body);
        return;
    }

    if (role->divider) {
        body["name"] = name_->text().trimmed();
        emit requestRoleManage(body);
        return;
    }

    body["permissions"] = QString::number(editedPermissions());
    if (!role->isEveryone()) {
        body["name"] = name_->text().trimmed();
        body["color"] = static_cast<qint64>(color_);
        body["hoist"] = hoist_->isChecked();
        body["mentionable"] = mentionable_->isChecked();
        body["selfAssignable"] = pickable_->isChecked() && everydayOnly(editedPermissions());
    }
    emit requestRoleManage(body);
}

void RolesSection::create(bool divider) {
    // Names are unique on the server, whatever their case: the first default not taken.
    const QString base = divider ? tr("label.newDividerName") : tr("label.newRoleName");
    const QVector<RoleDef> roles = session_->roles();
    auto taken = [&roles](const QString& name) {
        return std::any_of(roles.cbegin(), roles.cend(), [&name](const RoleDef& r) { return r.name.compare(name, Qt::CaseInsensitive) == 0; });
    };

    QString name = base;
    for (int n = 2; taken(name); ++n) name = QStringLiteral("%1 %2").arg(base).arg(n);

    QJsonObject body;
    body["action"] = QStringLiteral("create");
    body["name"] = name;
    if (divider) body["divider"] = true;
    else body["permissions"] = QString::number(0);
    emit requestRoleManage(body);
}

void RolesSection::turnIntoDivider() {
    const auto role = selected();
    if (!role || !looksLikeDivider(*role)) return;

    const quint64 id = role->id;
    const QString name = dividerNameFrom(role->name);
    synapsys::ui::askToConfirm(this, tr("messageBox.turnIntoDivider.title"),
                               tr("messageBox.turnIntoDivider.body").arg(role->name, name), [this, id, name] {
        QJsonObject body;
        body["action"] = QStringLiteral("to_divider");
        body["roleId"] = QString::number(id);
        body["name"] = name;
        emit requestRoleManage(body);
    });
}

void RolesSection::removeSelected() {
    const auto role = selected();
    if (!role || role->isBuiltin()) return;

    const quint64 id = role->id;
    synapsys::ui::askToConfirm(this, tr("messageBox.roleDelete.title"), tr("messageBox.roleDelete.body").arg(role->name),
                               [this, id] {
        QJsonObject body;
        body["action"] = QStringLiteral("delete");
        body["roleId"] = QString::number(id);
        emit requestRoleManage(body);
    });
}

void RolesSection::move(bool up) {
    const int row = list_->currentRow();
    const int other = up ? row - 1 : row + 1;
    if (row < 0 || other < 0 || other >= list_->count()) return;

    // The two swap slots; the server keeps every position the pair already holds.
    QJsonArray order;
    order.append(list_->item(up ? row : other)->data(kRoleIdRole).toString());
    order.append(list_->item(up ? other : row)->data(kRoleIdRole).toString());

    QJsonObject body;
    body["action"] = QStringLiteral("reorder");
    body["order"] = order;
    emit requestRoleManage(body);
}

void RolesSection::onManageResult(bool success, const QString& action, const QString& roleId, const QString& error) {
    if (!success) {
        synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.roleChangeFailed.title"), error);
        return;
    }

    // The list itself follows the role broadcast; here only the selection moves.
    if (action == QLatin1String("create")) selectedId_ = roleId.toULongLong();
    dirty_ = false;
    updateControls();
}
