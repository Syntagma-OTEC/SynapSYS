#include "OwnCodeDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/crypto/ApoptosisCode.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/dialogs/SecretField.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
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
}

OwnCodeDialog::OwnCodeDialog(const QString& username, QWidget* parent, const QString& otherCode)
    : PopupDialog(QStringLiteral("ownCodeDialog"), tr("label.title"), false, parent), username_(username), otherCode_(otherCode) {
    QVBoxLayout* v = body();
    addText(tr("label.intro"));

    password_ = new synapsys::ui::SecretField(tr("label.password"), this);
    code_ = new synapsys::ui::SecretField(tr("label.code"), this);
    confirm_ = new synapsys::ui::SecretField(tr("label.confirm"), this);
    for (synapsys::ui::SecretField* field : { password_, code_, confirm_ }) {
        v->addWidget(field);
        connect(field->edit(), &QLineEdit::textChanged, this, &OwnCodeDialog::refresh);
    }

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

    save_ = addButtons(tr("button.save"));
    connect(save_, &QPushButton::clicked, this, [this] {
        if (!save_->isEnabled()) return;
        emit chosen(code_->text(), password_->text());
        accept();
    });

    refresh();
    password_->edit()->setFocus();
}

OwnCodeDialog::~OwnCodeDialog() {
    for (synapsys::ui::SecretField* field : { password_, code_, confirm_ }) field->clear();
}

void OwnCodeDialog::refresh() {
    const synapsys::utils::CodeCheck check = synapsys::utils::checkApoptosisCode(
        code_->text(), confirm_->text(), password_->text(), username_, otherCode_);
    const bool met[RuleCount] = { check.meetsRules, check.notPassword, check.farEnough, check.notOtherCode, check.matches };

    for (int i = 0; i < RuleCount; ++i) {
        rules_[i].mark->setPixmap(met[i] ? synapsys::ui::tintedIcon(u"check", QStringLiteral("status-online")).pixmap(12, 12)
                                         : dot(devicePixelRatioF()));
        synapsys::ui::setStyleProperty(rules_[i].text, "met", met[i]);
    }

    save_->setEnabled(check.passes() && !password_->text().isEmpty());
}
