#include "RolesSection.h"
#include "src/theme/DisplayPrefs.h"
#include "PermissionNames.h"

#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"

#include <QCheckBox>
#include <QApplication>
#include <QCoreApplication>
#include <QJsonArray>
#include <QColorDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QScrollArea>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;

namespace {
    constexpr int kRoleIdRole = Qt::UserRole + 1;

    /**
     * @class RoleRowDelegate
     * @brief A role's row: its colour's dot and its name; a divider's: its name in small capitals and a line.
     *
     * The row's background, hovered and selected, is the theme's, as for any list.
     */
    class RoleRowDelegate : public QStyledItemDelegate {
    public:
        RoleRowDelegate(synapsys::session::ClientSession* session, QObject* parent)
            : QStyledItemDelegate(parent), session_(session) {}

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
                small.setPixelSize(synapsys::theme::DisplayPrefs::textPx(11));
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

            // A role that looks like a divider says so, in a small tag at the end.
            QRect text(r.left() + kDot + 8, r.top(), r.width() - kDot - 8, r.height());
            if (looksLikeDivider(*role)) {
                QFont small = option.font;
                small.setPixelSize(synapsys::theme::DisplayPrefs::textPx(11));
                const QFontMetrics fm(small);
                const QString tag = QCoreApplication::translate("RolesSection", "label.looksLikeDivider");
                const int width = fm.horizontalAdvance(tag) + 12;
                const QRectF pill(r.right() - width, r.center().y() - 9 + 0.5, width, 18);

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
    };
}

RolesSection::RolesSection(synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), session_(session)
{
    setObjectName("rolesSection");
    setMinimumHeight(480);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);
    root->addWidget(buildListPane(), 4);
    root->addWidget(buildEditorPane(), 7);

    connect(session_, &synapsys::session::ClientSession::rolesChanged, this, &RolesSection::reload);
    connect(session_, &synapsys::session::ClientSession::permissionsChanged, this, &RolesSection::updateControls);

    reload();
}

QWidget* RolesSection::buildListPane() {
    auto* pane = new QWidget(this);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);

    list_ = new QListWidget(pane);
    list_->setObjectName("rolesList");
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setItemDelegate(new RoleRowDelegate(session_, list_));
    layout->addWidget(list_, 1);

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

    auto* order = new QHBoxLayout;
    btnUp_ = new QToolButton(pane);
    btnUp_->setText(QStringLiteral("▲"));
    btnUp_->setToolTip(tr("tooltip.moveRoleUp"));
    btnDown_ = new QToolButton(pane);
    btnDown_->setText(QStringLiteral("▼"));
    btnDown_->setToolTip(tr("tooltip.moveRoleDown"));

    order->addWidget(btnUp_);
    order->addWidget(btnDown_);
    order->addStretch(1);
    layout->addLayout(order);

    connect(btnUp_, &QToolButton::clicked, this, [this] { move(true); });
    connect(btnDown_, &QToolButton::clicked, this, [this] { move(false); });

    auto* buttons = new QHBoxLayout;
    btnCreate_ = new QPushButton(tr("dialog.roles.create.button"), pane);
    btnCreate_->setProperty("class", "secondary");
    btnDivider_ = new QPushButton(tr("dialog.roles.createDivider.button"), pane);
    btnDivider_->setProperty("class", "secondary");
    btnDivider_->setToolTip(tr("tooltip.createDivider"));
    btnDelete_ = new QPushButton(tr("dialog.roles.delete.button"), pane);
    btnDelete_->setProperty("class", "destructive");

    buttons->addWidget(btnCreate_);
    buttons->addWidget(btnDivider_);
    buttons->addWidget(btnDelete_);
    layout->addLayout(buttons);

    connect(btnCreate_, &QPushButton::clicked, this, [this] { create(false); });
    connect(btnDivider_, &QPushButton::clicked, this, [this] { create(true); });
    connect(btnDelete_, &QPushButton::clicked, this, &RolesSection::removeSelected);

    return pane;
}

bool RolesSection::eventFilter(QObject* watched, QEvent* event) {
    if (watched == editorScroll_->viewport() && event->type() == QEvent::Resize) {
        // What two to a row need is known once they are laid out so, the first time the editor has a size.
        if (permissionColumns_ == 2) twoColumnsWidth_ = editor_->minimumSizeHint().width();
        const int columns = editorScroll_->viewport()->width() < twoColumnsWidth_ ? 1 : 2;
        if (columns != permissionColumns_) placePermissions(columns);
    }
    return QWidget::eventFilter(watched, event);
}

void RolesSection::placePermissions(int columns) {
    permissionColumns_ = columns;
    for (const auto& [grid, boxes] : std::as_const(permissionGrids_)) {
        for (QCheckBox* box : boxes) grid->removeWidget(box);
        for (int n = 0; n < boxes.size(); ++n) grid->addWidget(boxes[n], n / columns, n % columns);
    }
}

QWidget* RolesSection::buildEditorPane() {
    auto* frame = new QWidget(this);
    frame->setObjectName("roleEditor");
    frame->setAttribute(Qt::WA_StyledBackground, true);

    auto* v = new QVBoxLayout(frame);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(8);

    readOnly_ = new QLabel(frame);
    readOnly_->setObjectName("memberNote");
    readOnly_->setWordWrap(true);
    v->addWidget(readOnly_);

    // Scrolled when the window is short, so its permissions keep their size instead of being squeezed.
    editorScroll_ = new QScrollArea(frame);
    editorScroll_->setObjectName(QStringLiteral("sidePanelScroll"));
    editorScroll_->setWidgetResizable(true);
    editorScroll_->setFrameShape(QFrame::NoFrame);
    editorScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    editor_ = new QWidget(editorScroll_);
    editor_->setObjectName(QStringLiteral("sidePanelInner"));

    auto* ev = new QVBoxLayout(editor_);
    ev->setContentsMargins(0, 0, 0, 0);

    // A role whose name is mostly lines, and that gives nothing, is offered as a divider.
    suggestion_ = new QFrame(editor_);
    suggestion_->setObjectName("dividerSuggestion");
    auto* offer = new QHBoxLayout(suggestion_);
    offer->setContentsMargins(12, 10, 12, 10);
    offer->setSpacing(12);

    suggestionText_ = new QLabel(suggestion_);
    suggestionText_->setObjectName("dividerSuggestionText");
    suggestionText_->setTextFormat(Qt::PlainText);
    suggestionText_->setWordWrap(true);
    offer->addWidget(suggestionText_, 1);

    auto* turn = new QPushButton(tr("button.turnIntoDivider"), suggestion_);
    turn->setProperty("class", "primary");
    offer->addWidget(turn, 0, Qt::AlignVCenter);
    connect(turn, &QPushButton::clicked, this, &RolesSection::turnIntoDivider);
    ev->addWidget(suggestion_);

    dividerAbout_ = new QLabel(tr("label.dividerAbout"), editor_);
    dividerAbout_->setObjectName("memberNote");
    dividerAbout_->setWordWrap(true);
    ev->addWidget(dividerAbout_);

    auto* form = new QFormLayout;
    form_ = form;
    name_ = new QLineEdit(editor_);
    name_->setMaxLength(kRoleNameMaxLength);
    form->addRow(tr("label.roleName"), name_);

    colorButton_ = new QPushButton(editor_);
    // Width fixed for the swatch, height from the font, so the hex code fits.
    colorButton_->setFixedWidth(96);
    colorButton_->setCursor(Qt::PointingHandCursor);
    form->addRow(tr("label.roleColor"), colorButton_);

    hoist_ = new QCheckBox(tr("label.roleHoist"), editor_);
    mentionable_ = new QCheckBox(tr("label.roleMentionable"), editor_);
    form->addRow(QString(), hoist_);
    form->addRow(QString(), mentionable_);
    ev->addLayout(form);

    // How the divider heads its roles on a member card, under its name.
    dividerPreview_ = new QFrame(editor_);
    dividerPreview_->setObjectName("dividerPreview");
    auto* preview = new QVBoxLayout(dividerPreview_);
    preview->setContentsMargins(12, 10, 12, 12);
    preview->setSpacing(8);
    ev->addWidget(dividerPreview_);

    auto markDirty = [this] {
        if (!filling_) {
            dirty_ = true;
            updateControls();
        }
    };

    connect(name_, &QLineEdit::textEdited, this, markDirty);
    connect(name_, &QLineEdit::textEdited, this, [this] {
        if (const auto role = selected(); role && role->divider) fillDividerPreview();
    });
    connect(hoist_, &QCheckBox::toggled, this, markDirty);
    connect(mentionable_, &QCheckBox::toggled, this, markDirty);
    connect(colorButton_, &QPushButton::clicked, this, [this, markDirty] {
        auto* picker = new QColorDialog(color_ ? QColor::fromRgb(color_) : Qt::white);
        picker->setWindowTitle(tr("dialog.roleColor.title"));

        // Picked for the role it was opened on; another one selected since keeps its own.
        const quint64 role = selectedId_;
        connect(picker, &QColorDialog::colorSelected, this, [this, markDirty, role](const QColor& picked) {
            if (!picked.isValid() || role != selectedId_) return;

            color_ = static_cast<quint32>(picked.rgb()) & 0xFFFFFF;
            paintColorButton();
            markDirty();
        });
        synapsys::ui::Overlay::open(picker, this);
    });

    auto* serverBox = new QGroupBox(tr("label.serverPermissions"), editor_);
    auto* serverGrid = new QGridLayout(serverBox);
    auto* channelBox = new QGroupBox(tr("label.channelPermissions"), editor_);
    auto* channelGrid = new QGridLayout(channelBox);

    // What a channel holds besides messages: Create beside Manage, a kind to a row.
    auto* contentBox = new QGroupBox(tr("label.contentPermissions"), editor_);
    auto* contentGrid = new QGridLayout(contentBox);
    QVector<QCheckBox*> serverBoxes, channelBoxes, contentBoxes;

    for (Permission p : allPermissions()) {
        auto* box = new QCheckBox(synapsys::ui::permissionLabel(p), editor_);
        box->setToolTip(synapsys::ui::permissionHint(p));
        permissionBoxes_.insert(p, box);
        connect(box, &QCheckBox::toggled, this, markDirty);

        if (kContentPermissions & p) contentBoxes.append(box);
        else if (kChannelPermissions & p) channelBoxes.append(box);
        else serverBoxes.append(box);
    }

    // Two to a row, one in an editor too narrow for two.
    permissionGrids_ = { { serverGrid, serverBoxes }, { channelGrid, channelBoxes }, { contentGrid, contentBoxes } };
    placePermissions(2);

    ev->addWidget(serverBox);
    ev->addWidget(channelBox);
    ev->addWidget(contentBox);
    permissionGroups_ = { serverBox, channelBox, contentBox };
    ev->addStretch(1);

    auto* actions = new QHBoxLayout;
    actions->addStretch(1);
    btnRevert_ = new QPushButton(tr("dialog.roles.revert.button"), editor_);
    btnRevert_->setProperty("class", "secondary");
    btnSave_ = new QPushButton(tr("dialog.roles.save.button"), editor_);
    btnSave_->setProperty("class", "primary");

    actions->addWidget(btnRevert_);
    actions->addWidget(btnSave_);
    ev->addLayout(actions);

    connect(btnRevert_, &QPushButton::clicked, this, &RolesSection::showSelected);
    connect(btnSave_, &QPushButton::clicked, this, &RolesSection::save);

    editorScroll_->setWidget(editor_);
    editorScroll_->viewport()->installEventFilter(this);
    v->addWidget(editorScroll_, 1);
    return frame;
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

void RolesSection::paintColorButton() {
    if (color_ == 0) {
        colorButton_->setText(tr("label.noColor"));
        colorButton_->setStyleSheet(QString());
        return;
    }

    const QColor c = QColor::fromRgb(color_);
    colorButton_->setText(c.name().toUpper());
    colorButton_->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: %2; border-radius: 6px; }")
        .arg(c.name(), c.lightnessF() > 0.6 ? QStringLiteral("#000") : QStringLiteral("#fff")));
}

void RolesSection::showSelected() {
    const auto role = selected();
    filling_ = true;
    dirty_ = false;

    editorScroll_->setVisible(role.has_value());
    if (role) {
        name_->setText(role->name);
        color_ = role->color;
        paintColorButton();
        hoist_->setChecked(role->hoist);
        mentionable_->setChecked(role->mentionable);
        for (auto it = permissionBoxes_.constBegin(); it != permissionBoxes_.constEnd(); ++it)
            it.value()->setChecked((role->permissions & it.key()) != 0);

        // A divider is a name and a place: nothing else of a role's shows.
        const bool divider = role->divider;
        form_->setRowVisible(colorButton_, !divider);
        form_->setRowVisible(hoist_, !divider);
        form_->setRowVisible(mentionable_, !divider);
        for (QGroupBox* group : std::as_const(permissionGroups_)) group->setVisible(!divider);
        dividerAbout_->setVisible(divider);
        dividerPreview_->setVisible(divider);
        if (divider) fillDividerPreview();

        suggestionText_->setText(tr("label.dividerSuggestion").arg(role->name, dividerNameFrom(role->name)));
    }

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

    auto* title = new QLabel(tr("label.dividerOnCards"), dividerPreview_);
    title->setObjectName("dividerPreviewTitle");
    preview->addWidget(title);

    // The name being typed, as it will show.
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
    colorButton_->setEnabled(identity);
    hoist_->setEnabled(identity && !ownerOwn);
    mentionable_->setEnabled(identity && !ownerOwn);

    for (auto it = permissionBoxes_.constBegin(); it != permissionBoxes_.constEnd(); ++it) {
        const quint64 bit = it.key();
        bool allowed = editable && !ownerOwn;
        // Only what the actor holds can be handed out; what the role already
        // has may stay or go either way.
        if (allowed && !(mine & bit) && !hasPermission(mine, Administrator) && !(role->permissions & bit)) allowed = false;
        if (allowed && role->isEveryone() && (kNeverOnEveryone & bit)) allowed = false;
        it.value()->setEnabled(allowed);
    }

    btnSave_->setEnabled(editable && dirty_ && !name_->text().trimmed().isEmpty());
    btnRevert_->setEnabled(editable && dirty_);
    btnCreate_->setEnabled(mayManage);
    btnDivider_->setEnabled(mayManage);
    btnDelete_->setEnabled(identity && !role->isOwner());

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
