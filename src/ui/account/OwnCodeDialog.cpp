#include "OwnCodeDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/crypto/ApoptosisCode.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace {
    enum RuleIndex { Rules, NotPassword, FarEnough, NotOther, Match, RuleCount };

    /** @brief A rule not met yet: a small dot, as the board draws it. */
    QPixmap dot(qreal ratio) {
        QPixmap pixmap(QSize(12, 12) * ratio);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")));
        p.drawEllipse(QRectF(4, 4, 4, 4));
        return pixmap;
    }

    /** @brief A labelled field, as the board draws it: the label over the box. */
    QLineEdit* field(const QString& label, QVBoxLayout* into, QWidget* parent) {
        auto* block = new QVBoxLayout;
        block->setSpacing(6);
        auto* name = new QLabel(label, parent);
        name->setObjectName("ownCodeLabel");
        auto* edit = new QLineEdit(parent);
        edit->setEchoMode(QLineEdit::Password);
        edit->setMaxLength(synapsys::utils::kPasswordMaxLength);
        name->setBuddy(edit);
        block->addWidget(name);
        block->addWidget(edit);
        into->addLayout(block);
        return edit;
    }
}

OwnCodeDialog::OwnCodeDialog(const QString& username, QWidget* parent, const QString& otherCode)
    : QDialog(parent), username_(username), otherCode_(otherCode) {
    setObjectName("ownCodeDialog");
    setWindowTitle(tr("label.title"));
    setMinimumWidth(540);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(28, 24, 28, 24);
    v->setSpacing(14);

    auto* title = new QLabel(tr("label.title"), this);
    title->setObjectName("ownCodeTitle");
    auto* intro = new QLabel(tr("label.intro"), this);
    intro->setObjectName("memberNote");
    intro->setWordWrap(true);
    v->addWidget(title);
    v->addWidget(intro);

    password_ = field(tr("label.password"), v, this);
    code_ = field(tr("label.code"), v, this);
    confirm_ = field(tr("label.confirm"), v, this);

    // Two columns, as the board lays them out.
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(4);
    const QString words[RuleCount] = { tr("label.ruleRules"), tr("label.ruleNotPassword"),
                                       tr("label.ruleFarEnough").arg(synapsys::utils::kMinCodeDistance),
                                       tr("label.ruleNotOther"), tr("label.ruleMatch") };
    int shown = 0;
    for (int i = 0; i < RuleCount; ++i) {
        Rule rule;
        auto* row = new QWidget(this);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);
        rule.mark = new QLabel(row);
        rule.mark->setFixedSize(12, 12);
        rule.text = new QLabel(words[i], row);
        rule.text->setObjectName("ownCodeRule");
        rule.text->setTextFormat(Qt::PlainText);
        h->addWidget(rule.mark);
        h->addWidget(rule.text, 1);

        // The owner's other code only where there is one.
        if (i == NotOther && otherCode_.isEmpty()) row->hide();
        else {
            grid->addWidget(row, shown / 2, shown % 2);
            ++shown;
        }
        rules_.append(rule);
    }
    v->addLayout(grid);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    save_ = new QPushButton(tr("button.save"), this);
    save_->setProperty("class", "primary");
    save_->setEnabled(false);
    buttons->addWidget(cancel);
    buttons->addWidget(save_);
    v->addSpacing(4);
    v->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(save_, &QPushButton::clicked, this, [this] {
        if (save_->isEnabled()) accept();
    });
    for (QLineEdit* edit : { password_, code_, confirm_ })
        connect(edit, &QLineEdit::textChanged, this, &OwnCodeDialog::refresh);

    refresh();
    password_->setFocus();
}

OwnCodeDialog::~OwnCodeDialog() {
    for (QLineEdit* edit : { password_, code_, confirm_ }) edit->clear();
}

QString OwnCodeDialog::password() const { return password_->text(); }

QString OwnCodeDialog::code() const { return code_->text(); }

void OwnCodeDialog::refresh() {
    const synapsys::utils::CodeCheck check = synapsys::utils::checkApoptosisCode(
        code_->text(), confirm_->text(), password_->text(), username_, otherCode_);
    const bool met[RuleCount] = { check.meetsRules, check.notPassword, check.farEnough, check.notOtherCode, check.matches };

    for (int i = 0; i < RuleCount; ++i) {
        rules_[i].mark->setPixmap(met[i] ? synapsys::ui::tintedIcon(u"check", QStringLiteral("status-online")).pixmap(12, 12)
                                         : dot(devicePixelRatioF()));
        rules_[i].text->setProperty("met", met[i]);
        rules_[i].text->style()->unpolish(rules_[i].text);
        rules_[i].text->style()->polish(rules_[i].text);
    }

    save_->setEnabled(check.passes() && !password_->text().isEmpty());
}
