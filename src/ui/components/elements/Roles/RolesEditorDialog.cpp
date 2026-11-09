#include "RolesEditorDialog.h"

#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>

namespace rm = synapsys::model::rolemenu;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("RolesEditorDialog", key); }

    QLabel* label(const QString& words, const char* objectName, QWidget* parent, bool wrap = false) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(wrap);
        return l;
    }
}

/**
 * @class RolesEditorGroup
 * @brief One group in the editor: a handle to drag it by, its name, its rule, its roles and a bin.
 */
class RolesEditorGroup : public QFrame {
public:
    RolesEditorGroup(RolesEditorDialog* dialog, const RolesView::Group& group, QWidget* parent)
        : QFrame(parent), dialog_(dialog) {
        setObjectName(QStringLiteral("rolesEditGroup"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(12, 10, 12, 10);
        v->setSpacing(8);

        auto* top = new QHBoxLayout;
        top->setSpacing(8);

        handle_ = new QLabel(this);
        handle_->setObjectName(QStringLiteral("rolesEditHandle"));
        handle_->setPixmap(synapsys::ui::themedIcon(u"drag").pixmap(16, 16));
        handle_->setCursor(Qt::OpenHandCursor);
        handle_->setToolTip(text("tooltip.dragGroup"));
        handle_->installEventFilter(this);
        top->addWidget(handle_);

        name_ = new QLineEdit(group.name, this);
        name_->setMaxLength(rm::kMaxGroupName);
        name_->setPlaceholderText(text("placeholder.groupName"));
        name_->setAccessibleName(text("placeholder.groupName"));
        // As wide as the board has it while there is room, narrower before the row would run past the card.
        name_->setMinimumWidth(kNameLeast);
        name_->setMaximumWidth(210);
        name_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        top->addWidget(name_, 1);
        top->addStretch(0);
        top_ = top;

        // One, many, or up to a number: one switch in three parts, the number beside it when it counts. Beside the
        // name while it fits, on a line of its own under it when not.
        mode_ = new QWidget(this);
        mode_->setObjectName(QStringLiteral("rolesEditMode"));
        auto* mh = new QHBoxLayout(mode_);
        mh->setContentsMargins(0, 0, 0, 0);
        mh->setSpacing(8);
        auto* segments = new QFrame(mode_);
        segments->setObjectName(QStringLiteral("reflexSegments"));
        auto* sh = new QHBoxLayout(segments);
        sh->setContentsMargins(1, 1, 1, 1);
        sh->setSpacing(0);
        modes_ = new QButtonGroup(this);
        for (rm::Mode m : { rm::Mode::One, rm::Mode::Many, rm::Mode::UpTo }) {
            auto* b = new QPushButton(segments);
            b->setObjectName(QStringLiteral("reflexSegment"));
            b->setCheckable(true);
            b->setCursor(Qt::PointingHandCursor);
            modes_->addButton(b, static_cast<int>(m));
            sh->addWidget(b);
        }
        mh->addWidget(segments);

        max_ = new QSpinBox(mode_);
        max_->setRange(2, rm::kMaxRoles);
        max_->setValue(group.mode == rm::Mode::UpTo ? std::max(2, group.max) : 3);
        max_->setAccessibleName(text("label.upToHowMany"));
        max_->setFixedWidth(64);
        mh->addWidget(max_);
        top->addWidget(mode_);

        auto* bin = new QToolButton(this);
        bin->setObjectName(QStringLiteral("rolesEditRemove"));
        bin->setIcon(synapsys::ui::themedIcon(u"del", synapsys::ui::IconTone::Danger));
        bin->setToolTip(text("tooltip.removeGroup"));
        bin->setAccessibleName(text("tooltip.removeGroup"));
        bin->setCursor(Qt::PointingHandCursor);
        bin->setAutoRaise(true);
        top->addWidget(bin);
        bin_ = bin;
        v->addLayout(top);

        // Where the switch goes when the row is too narrow for it, lined up with the name.
        below_ = new QHBoxLayout;
        below_->setContentsMargins(24, 0, 0, 0);
        below_->setSpacing(0);
        v->addLayout(below_);

        // Its roles, as chips that wrap, then the way to add one.
        pills_ = new QWidget(this);
        pills_->setObjectName(QStringLiteral("rolesEditPills"));
        flow_ = new FlowLayout(pills_, 6);
        flow_->setContentsMargins(24, 0, 0, 0);
        add_ = new QPushButton(text("button.addRole"), pills_);
        add_->setObjectName(QStringLiteral("rolesAddRole"));
        add_->setCursor(Qt::PointingHandCursor);
        v->addWidget(pills_);

        for (const RolesView::Role& r : group.roles) roles_.append({ r.id, r.about });
        modes_->button(static_cast<int>(group.mode))->setChecked(true);

        connect(name_, &QLineEdit::textChanged, this, [this] { dialog_->refresh(); });
        connect(modes_, &QButtonGroup::idClicked, this, [this] { showMode(); });
        connect(max_, &QSpinBox::valueChanged, this, [this] { dialog_->refresh(); });
        connect(bin, &QToolButton::clicked, this, [this] {
            dialog_->groups_.removeOne(this);
            hide();
            deleteLater();
            dialog_->refresh();
        });
        connect(add_, &QPushButton::clicked, this, [this] { offerRoles(); });

        showMode();
        rebuildPills();
    }

    QString name() const { return name_->text().simplified(); }
    int roleCount() const { return static_cast<int>(roles_.size()); }
    bool holds(quint64 roleId) const {
        return std::any_of(roles_.cbegin(), roles_.cend(), [roleId](const Entry& e) { return e.id == roleId; });
    }

    QJsonObject toJson() const {
        QJsonArray roles;
        for (const Entry& e : roles_) {
            QJsonObject r{ {"id", QString::number(e.id)} };
            if (!e.about.trimmed().isEmpty()) r["about"] = e.about.simplified();
            roles.append(r);
        }
        const auto mode = static_cast<rm::Mode>(modes_->checkedId());
        QJsonObject g{ {"name", name()}, {"mode", rm::modeKey(mode)}, {"roles", roles} };
        if (mode == rm::Mode::UpTo) g["max"] = max_->value();
        return g;
    }

    /** @brief Whether "Add a role" offers anything, and the page has room. */
    void setCanAdd(bool can) { add_->setEnabled(can); }

    /** @brief Builds the chips again, after a role came or went or the language changed. */
    void rebuildPills() {
        while (QLayoutItem* item = flow_->takeAt(0)) {
            if (QWidget* w = item->widget(); w && w != add_) w->deleteLater();
            delete item;
        }
        for (const Entry& e : std::as_const(roles_)) {
            const auto choice = std::find_if(dialog_->choices_.cbegin(), dialog_->choices_.cend(),
                                             [&e](const RolesEditorDialog::Choice& c) { return c.id == e.id; });
            const QString name = choice != dialog_->choices_.cend() ? choice->name : text("label.roleGone");
            const QColor colour = choice != dialog_->choices_.cend() && choice->color ? QColor::fromRgb(choice->color) : QColor();
            const quint64 id = e.id;
            auto* pill = new RolePill(name, colour, [this, id] {
                // After the click is done with: the chip goes with the row it is in.
                QMetaObject::invokeMethod(this, [this, id] {
                    roles_.removeIf([id](const Entry& x) { return x.id == id; });
                    rebuildPills();
                    dialog_->refresh();
                }, Qt::QueuedConnection);
            }, pills_);
            pill->setRemoveTip(text("tooltip.removeFromGroup"));
            pill->setNote(e.about.isEmpty() ? text("tooltip.addLine") : e.about);
            pill->setProperty("roleId", QString::number(id));
            pill->setCursor(Qt::PointingHandCursor);
            pill->installEventFilter(this);
            flow_->addWidget(pill);
        }
        flow_->addWidget(add_);
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QFrame::resizeEvent(event);
        placeMode();
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        // Dragged by its handle, to where the pointer goes.
        if (watched == handle_) {
            if (event->type() == QEvent::MouseButtonPress) {
                handle_->setCursor(Qt::ClosedHandCursor);
                dragging_ = true;
                return true;
            }
            if (event->type() == QEvent::MouseMove && dragging_) {
                dialog_->dragGroup(this, static_cast<QMouseEvent*>(event)->globalPosition().toPoint().y());
                return true;
            }
            if (event->type() == QEvent::MouseButtonRelease) {
                handle_->setCursor(Qt::OpenHandCursor);
                dragging_ = false;
                return true;
            }
        }

        // A chip clicked, not on its X: the line its tile shows under the name.
        if (auto* pill = qobject_cast<RolePill*>(watched); pill && event->type() == QEvent::MouseButtonRelease) {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton && mouse->position().x() < pill->width() - 22) {
                editAbout(pill->property("roleId").toString().toULongLong(), pill);
                return true;
            }
        }
        return QFrame::eventFilter(watched, event);
    }

private:
    struct Entry {
        quint64 id = 0;
        QString about;
    };

    /** @brief The narrowest the name gets before the switch goes under it. */
    static constexpr int kNameLeast = 120;

    void showMode() {
        max_->setVisible(modes_->checkedId() == static_cast<int>(rm::Mode::UpTo));
        modes_->button(static_cast<int>(rm::Mode::One))->setText(text("label.modeOne"));
        modes_->button(static_cast<int>(rm::Mode::Many))->setText(text("label.modeMany"));
        modes_->button(static_cast<int>(rm::Mode::UpTo))->setText(text("label.modeUpTo"));
        placeMode();
    }

    /** @brief The switch beside the name when the row holds both, under it when not. */
    void placeMode() {
        const QMargins m = layout()->contentsMargins();
        const int gaps = top_->spacing() * 3;
        const int needed = handle_->sizeHint().width() + kNameLeast + mode_->sizeHint().width() + bin_->sizeHint().width() + gaps;
        const bool beside = width() - m.left() - m.right() >= needed;
        if (beside == (mode_->parentWidget() && top_->indexOf(mode_) >= 0)) return;

        if (beside) {
            below_->removeWidget(mode_);
            top_->insertWidget(top_->indexOf(bin_), mode_);
        } else {
            top_->removeWidget(mode_);
            below_->addWidget(mode_, 0, Qt::AlignLeft);
        }
    }

    void offerRoles() {
        // On the heap and shown without waiting: if this dialog is torn down while the menu is open (the
        // connection drops), the menu goes with it instead of being deleted under a running event loop.
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const RolesEditorDialog::Choice& c : std::as_const(dialog_->choices_)) {
            if (!c.offered || dialog_->onPage(c.id)) continue;
            QAction* a = menu->addAction(synapsys::ui::literalMnemonic(c.name));
            const quint64 id = c.id;
            connect(a, &QAction::triggered, this, [this, id] {
                roles_.append({ id, QString() });
                rebuildPills();
                dialog_->refresh();
            });
        }
        if (menu->isEmpty()) menu->addAction(text("label.noRolesToAdd"))->setEnabled(false);
        menu->popup(add_->mapToGlobal(QPoint(0, add_->height())));
    }

    void editAbout(quint64 roleId, QWidget* at) {
        auto entry = std::find_if(roles_.begin(), roles_.end(), [roleId](const Entry& e) { return e.id == roleId; });
        if (entry == roles_.end()) return;

        // Heap menu, shown without waiting (see offerRoles); the line is read when the menu hides.
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        auto* holder = new QWidget(menu);
        holder->setObjectName(QStringLiteral("rolesAboutEditor"));
        auto* v = new QVBoxLayout(holder);
        v->setContentsMargins(10, 8, 10, 8);
        v->setSpacing(4);
        v->addWidget(label(text("label.aboutLine"), "createChannelSection", holder));
        auto* line = new QLineEdit(entry->about, holder);
        line->setMaxLength(rm::kMaxAbout);
        line->setPlaceholderText(text("placeholder.aboutLine"));
        line->setMinimumWidth(260);
        v->addWidget(line);
        auto* action = new QWidgetAction(menu);
        action->setDefaultWidget(holder);
        menu->addAction(action);
        connect(line, &QLineEdit::returnPressed, menu, &QMenu::close);
        connect(menu, &QMenu::aboutToHide, this, [this, roleId, guarded = QPointer<QLineEdit>(line)] {
            // The entry is looked up again: the list may have changed while the menu was open.
            if (!guarded) return;
            auto found = std::find_if(roles_.begin(), roles_.end(), [roleId](const Entry& e) { return e.id == roleId; });
            if (found == roles_.end()) return;

            found->about = guarded->text().simplified();
            rebuildPills();
        });
        QMetaObject::invokeMethod(line, [line] { line->setFocus(); }, Qt::QueuedConnection);
        menu->popup(at->mapToGlobal(QPoint(0, at->height())));
    }

    RolesEditorDialog* dialog_;
    QLabel* handle_ = nullptr;
    QLineEdit* name_ = nullptr;
    QHBoxLayout* top_ = nullptr;
    QHBoxLayout* below_ = nullptr;
    QWidget* mode_ = nullptr;
    QToolButton* bin_ = nullptr;
    QButtonGroup* modes_ = nullptr;
    QSpinBox* max_ = nullptr;
    QWidget* pills_ = nullptr;
    FlowLayout* flow_ = nullptr;
    QPushButton* add_ = nullptr;
    QList<Entry> roles_;
    bool dragging_ = false;
};

RolesEditorDialog::RolesEditorDialog(const QString& title, const QString& description, const QList<RolesView::Group>& groups,
                                     const QList<Choice>& choices, QWidget* parent)
    : QDialog(parent), choices_(choices) {
    setObjectName(QStringLiteral("rolesEditorDialog"));
    setWindowTitle(text("dialog.rolesEditor.title"));
    setMinimumSize(600, 560);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);

    // Its heading, as the board has it: the title large, what it is for under it.
    auto* heading = new QVBoxLayout;
    heading->setSpacing(4);
    heading->addWidget(label(windowTitle(), "createChannelTitle", this));
    heading->addWidget(label(text("label.rolesEditorSub"), "createChannelWhere", this, true));
    root->addLayout(heading);
    root->addSpacing(4);

    // Its heading: the app's own unless it says otherwise, for a server with more than one.
    root->addWidget(label(text("label.pageTitle"), "createChannelSection", this));
    title_ = new QLineEdit(title, this);
    title_->setMaxLength(rm::kMaxTitle);
    title_->setPlaceholderText(QCoreApplication::translate("RolesView", "label.rolesTitle"));
    title_->setAccessibleName(text("label.pageTitle"));
    root->addWidget(title_);

    root->addWidget(label(text("label.description"), "createChannelSection", this));
    description_ = new QLineEdit(description, this);
    description_->setMaxLength(rm::kMaxDescription);
    description_->setPlaceholderText(text("placeholder.description"));
    description_->setAccessibleName(text("label.description"));
    description_->setCursorPosition(0);
    root->addWidget(description_);

    groupsLabel_ = label(QString(), "createChannelSection", this);
    root->addWidget(groupsLabel_);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    groupsBox_ = new QVBoxLayout(inner);
    groupsBox_->setContentsMargins(0, 0, 4, 0);
    groupsBox_->setSpacing(8);
    groupsBox_->addStretch(1);
    scroll->setWidget(inner);
    root->addWidget(scroll, 1);

    // A group more, and what "Add a role" offers.
    auto* foot = new QHBoxLayout;
    foot->setSpacing(8);
    addGroup_ = new QPushButton(synapsys::ui::themedIcon(u"plus"), text("button.addGroup"), this);
    addGroup_->setProperty("class", QStringLiteral("secondary"));
    addGroup_->setCursor(Qt::PointingHandCursor);
    connect(addGroup_, &QPushButton::clicked, this, [this, scroll] {
        RolesEditorGroup* g = addGroup(RolesView::Group{});
        refresh();
        QMetaObject::invokeMethod(scroll, [scroll, g] {
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            g->findChild<QLineEdit*>()->setFocus();
        }, Qt::QueuedConnection);
    });
    foot->addWidget(addGroup_);
    foot->addStretch(1);
    auto* note = label(text("label.onlyPickable"), "createChannelWhere", this, true);
    foot->addWidget(note, 1);
    root->addLayout(foot);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    save_ = buttons->addButton(text("button.save"), QDialogButtonBox::AcceptRole);
    save_->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    for (const RolesView::Group& g : groups) addGroup(g);
    refresh();
    title_->setFocus();
}

RolesEditorGroup* RolesEditorDialog::addGroup(const RolesView::Group& group) {
    auto* row = new RolesEditorGroup(this, group, groupsBox_->parentWidget());
    groupsBox_->insertWidget(groupsBox_->count() - 1, row);
    groups_.append(row);
    return row;
}

void RolesEditorDialog::dragGroup(RolesEditorGroup* group, int globalY) {
    // Its place is before the first group whose middle is below the pointer.
    const int from = static_cast<int>(groups_.indexOf(group));
    if (from < 0) return;
    int to = 0;
    for (RolesEditorGroup* other : std::as_const(groups_)) {
        if (other == group) continue;
        const int middle = other->mapToGlobal(QPoint(0, other->height() / 2)).y();
        if (globalY > middle) ++to;
    }
    if (to == from) return;

    groups_.move(from, to);
    groupsBox_->removeWidget(group);
    groupsBox_->insertWidget(to, group);
}

bool RolesEditorDialog::onPage(quint64 roleId) const {
    return std::any_of(groups_.cbegin(), groups_.cend(), [roleId](const RolesEditorGroup* g) { return g->holds(roleId); });
}

int RolesEditorDialog::rolesOnPage() const {
    int n = 0;
    for (const RolesEditorGroup* g : groups_) n += g->roleCount();
    return n;
}

void RolesEditorDialog::refresh() {
    groupsLabel_->setText(text("label.groupsCount").arg(groups_.size()).arg(rm::kMaxGroups));
    addGroup_->setEnabled(groups_.size() < rm::kMaxGroups);

    // Something left to add, and room for it on the page.
    const bool room = rolesOnPage() < rm::kMaxRoles;
    const bool left = std::any_of(choices_.cbegin(), choices_.cend(), [this](const Choice& c) { return c.offered && !onPage(c.id); });
    for (RolesEditorGroup* g : std::as_const(groups_)) g->setCanAdd(room && left);

    // Every group named before it is saved.
    save_->setEnabled(std::all_of(groups_.cbegin(), groups_.cend(), [](const RolesEditorGroup* g) { return !g->name().isEmpty(); }));
}

QString RolesEditorDialog::title() const {
    return title_->text().simplified();
}

QString RolesEditorDialog::description() const {
    return description_->text().simplified();
}

QJsonArray RolesEditorDialog::groupsJson() const {
    QJsonArray out;
    for (const RolesEditorGroup* g : groups_) out.append(g->toJson());
    return out;
}
