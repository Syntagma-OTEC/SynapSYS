#include "VoiceRoomDialog.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePicker.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QVBoxLayout>

using synapsys::model::RoleDef;

namespace {
    /** @brief Most roles a room is kept to, as the server takes them. */
    constexpr int kMaxRoles = 10;

    /** @brief The highest people limit. */
    constexpr int kMaxLimit = 99;

    QLabel* plain(const QString& words, const char* name, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QLatin1String(name));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @return A section's label: small capitals, as the board has them. */
    QLabel* section(const QString& words, QWidget* parent) {
        QLabel* l = plain(words.toUpper(), "createChannelSection", parent);
        l->setWordWrap(false);
        QFont f = l->font();
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        l->setFont(f);
        return l;
    }
}

VoiceRoomDialog::VoiceRoomDialog(synapsys::session::ClientSession* session, const QString& channelName, const Values& values,
                                 bool isNew, bool temporary, bool canDelete, QWidget* parent)
    : QDialog(parent), session_(session), roles_(values.roles) {
    setObjectName(QStringLiteral("voiceRoomDialog"));
    setWindowTitle(tr("dialog.voiceRoom.title"));
    setMinimumWidth(470);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(6);

    // Heading: what this is, and where.
    root->addWidget(plain(windowTitle(), "createChannelTitle", this));
    const QString where = isNew ? tr("label.voiceRoomNewIn").arg(channelName) : tr("label.voiceRoomIn").arg(values.name, channelName);
    root->addWidget(plain(where, "createChannelWhere", this));
    if (temporary) root->addWidget(plain(tr("label.voiceRoomTemporaryNote"), "createChannelWhere", this));
    root->addSpacing(8);

    // Name.
    QLabel* nameLabel = section(tr("label.voiceRoomName"), this);
    root->addWidget(nameLabel);
    name_ = new QLineEdit(values.name, this);
    name_->setMaxLength(kMaxName);
    name_->setPlaceholderText(tr("placeholder.voiceRoomName"));
    nameLabel->setBuddy(name_);
    root->addWidget(name_);
    root->addSpacing(10);

    // People limit: 0 is none.
    auto* limitHead = new QHBoxLayout;
    QLabel* limitLabel = section(tr("label.voiceRoomLimit"), this);
    limitHead->addWidget(limitLabel, 1);
    limitValue_ = plain(QString(), "voiceRoomLimitValue", this);
    limitValue_->setWordWrap(false);
    limitHead->addWidget(limitValue_);
    root->addLayout(limitHead);
    limit_ = new QSlider(Qt::Horizontal, this);
    limit_->setRange(0, kMaxLimit);
    limit_->setValue(std::clamp(values.limit, 0, kMaxLimit));
    limit_->setAccessibleName(tr("label.voiceRoomLimit"));
    limitLabel->setBuddy(limit_);
    root->addWidget(limit_);
    auto* legend = new QHBoxLayout;
    legend->addWidget(plain(tr("label.voiceRoomNoLimit"), "createChannelWhere", this), 1);
    QLabel* most = plain(QString::number(kMaxLimit), "createChannelWhere", this);
    most->setWordWrap(false);
    legend->addWidget(most);
    root->addLayout(legend);
    root->addSpacing(8);

    // Who can join: everyone who may join the channel, or some roles.
    root->addWidget(section(tr("label.voiceRoomWho"), this));
    who_ = new QButtonGroup(this);
    auto addChoice = [this, root](int id, const QString& title, const QString& note) {
        auto* choice = new QRadioButton(title, this);
        who_->addButton(choice, id);
        root->addWidget(choice);
        QLabel* line = plain(note, "createChannelWhere", this);
        line->setContentsMargins(26, 0, 0, 2);
        root->addWidget(line);
    };
    addChoice(0, tr("label.voiceRoomEveryone").arg(channelName), tr("label.voiceRoomEveryoneNote"));
    addChoice(1, tr("label.voiceRoomSomeRoles"), tr("label.voiceRoomSomeRolesNote"));
    who_->button(values.roles.isEmpty() ? 0 : 1)->setChecked(true);

    rolesRow_ = new QWidget(this);
    rolesRow_->setObjectName(QStringLiteral("voiceRoomRoles"));
    auto* pillRow = new QHBoxLayout(rolesRow_);
    pillRow->setContentsMargins(26, 2, 0, 2);
    pillRow->setSpacing(6);
    pills_ = new QWidget(rolesRow_);
    pills_->setObjectName(QStringLiteral("channelModerationPills"));
    new FlowLayout(pills_, 6);
    pillRow->addWidget(pills_, 1);
    addRole_ = new QPushButton(QStringLiteral("+"), rolesRow_);
    addRole_->setObjectName(QStringLiteral("memberCardAdd"));
    addRole_->setAccessibleName(tr("tooltip.voiceRoomAddRole"));
    addRole_->setToolTip(tr("tooltip.voiceRoomAddRole"));
    addRole_->setCursor(Qt::PointingHandCursor);
    pillRow->addWidget(addRole_, 0, Qt::AlignTop);
    root->addWidget(rolesRow_);
    root->addSpacing(8);

    // Push to talk only.
    auto* pttRow = new QHBoxLayout;
    auto* pttText = new QVBoxLayout;
    pttText->setSpacing(2);
    QLabel* pttTitle = plain(tr("label.voiceRoomPtt"), "voiceRoomPttTitle", this);
    pttText->addWidget(pttTitle);
    pttText->addWidget(plain(tr("label.voiceRoomPttNote"), "createChannelWhere", this));
    pttRow->addLayout(pttText, 1);
    ptt_ = new ToggleSwitch(this);
    ptt_->setChecked(values.pttOnly);
    ptt_->setAccessibleName(tr("label.voiceRoomPtt"));
    pttRow->addWidget(ptt_, 0, Qt::AlignVCenter);
    root->addLayout(pttRow);
    root->addSpacing(14);

    // Delete at the left, Cancel and Save at the right.
    auto* buttons = new QHBoxLayout;
    if (!isNew && canDelete) {
        auto* remove = new QPushButton(tr("button.voiceRoomDelete"), this);
        remove->setObjectName(QStringLiteral("voiceRoomDelete"));
        remove->setCursor(Qt::PointingHandCursor);
        connect(remove, &QPushButton::clicked, this, [this] { done(kDeleted); });
        buttons->addWidget(remove);
    }
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel);
    save_ = new QPushButton(tr("button.voiceRoomSave"), this);
    save_->setProperty("class", "primary");
    save_->setDefault(true);
    connect(save_, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(save_);
    root->addLayout(buttons);

    picker_ = new RolePicker(this);
    connect(addRole_, &QPushButton::clicked, this, [this] {
        if (!session_) return;

        // Any role but @everyone and the dividers, and none already picked.
        QVector<quint64> offered;
        for (const RoleDef& r : session_->roles())
            if (!r.isEveryone() && !r.divider && !roles_.contains(r.id)) offered.append(r.id);
        if (offered.isEmpty() || roles_.size() >= kMaxRoles) return;
        picker_->popUp(session_->roles(), offered, QRect(addRole_->mapToGlobal(QPoint(0, 0)), addRole_->size()));
    });
    connect(picker_, &RolePicker::picked, this, [this](const QVector<quint64>& picked) {
        for (quint64 role : picked)
            if (!roles_.contains(role) && roles_.size() < kMaxRoles) roles_.append(role);
        rebuildPills();
        refreshState();
    });
    connect(name_, &QLineEdit::textChanged, this, &VoiceRoomDialog::refreshState);
    connect(limit_, &QSlider::valueChanged, this, &VoiceRoomDialog::refreshState);
    connect(who_, &QButtonGroup::idToggled, this, &VoiceRoomDialog::refreshState);

    rebuildPills();
    refreshState();
    name_->setFocus();
}

VoiceRoomDialog::Values VoiceRoomDialog::values() const {
    Values v;
    v.name = name_->text().simplified();
    v.limit = limit_->value();
    if (who_->checkedId() == 1) v.roles = roles_;
    v.pttOnly = ptt_->isChecked();
    return v;
}

void VoiceRoomDialog::rebuildPills() {
    QLayout* flow = pills_->layout();
    while (QLayoutItem* item = flow->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    if (!session_) return;

    for (quint64 id : std::as_const(roles_)) {
        const auto role = session_->role(id);
        if (!role) continue;
        auto* pill = new RolePill(role->name, role->color ? QColor::fromRgb(role->color) : QColor(), [this, id] {
            roles_.removeAll(id);
            rebuildPills();
            refreshState();
        }, pills_);
        flow->addWidget(pill);
    }
}

void VoiceRoomDialog::refreshState() {
    limitValue_->setText(limit_->value() == 0 ? tr("label.voiceRoomNoLimit") : QString::number(limit_->value()));
    limit_->setAccessibleDescription(limitValue_->text());

    const bool someRoles = who_->checkedId() == 1;
    rolesRow_->setVisible(someRoles);
    addRole_->setEnabled(roles_.size() < kMaxRoles);

    // Some roles with none picked would let nobody in by themselves.
    save_->setEnabled(!name_->text().simplified().isEmpty() && (!someRoles || !roles_.isEmpty()));
    updateGeometry();  // The overlay fits its card to the roles row coming and going.
}
