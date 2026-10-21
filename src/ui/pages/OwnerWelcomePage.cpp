#include "OwnerWelcomePage.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
    /** @brief The body's width from which a step's button sits beside its words. */
    constexpr int kButtonBesideWords = 520;
}

void OwnerWelcomePage::resizeEvent(QResizeEvent* event) {
    Page::resizeEvent(event);

    // Under the words, the button keeps its width at the left, where the words start.
    const bool stacked = body()->width() < kButtonBesideWords;
    for (const Row& row : rows_) {
        row.line->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        row.line->setAlignment(row.go, stacked ? Qt::AlignLeft : Qt::AlignVCenter);
    }
}

OwnerWelcomePage::OwnerWelcomePage(QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::Session, parent) {
    setContentMaximumWidth(720);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    // Across only if even the narrowest arrangement does not fit: nothing is ever cut off.
    auto* scroll = new QScrollArea(body());
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    auto* content = new QWidget;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 14, 0);
    v->setSpacing(12);

    scroll->setWidget(content);
    bodyLayout->addWidget(scroll);

    intro_ = new QLabel(content);
    intro_->setWordWrap(true);
    v->addWidget(intro_);
    v->addSpacing(4);

    // Starting from a template comes first, marked out: it sets up the channels and roles below at once.
    const Step steps[5] = { Step::Template, Step::Invites, Step::Channels, Step::Roles, Step::Profile };
    for (int i = 0; i < 5; ++i) {
        auto* card = new QFrame(content);
        card->setObjectName(i == 0 ? "templateWelcomeCard" : "recoveryCard");
        auto* row = new QHBoxLayout(card);
        row->setContentsMargins(18, 14, 18, 14);
        row->setSpacing(16);

        auto* text = new QVBoxLayout;
        text->setSpacing(4);

        rows_[i].heading = new QLabel(card);
        rows_[i].heading->setObjectName("recoveryCardHeading");
        rows_[i].info = new QLabel(card);
        rows_[i].info->setObjectName("memberNote");
        rows_[i].info->setWordWrap(true);
        text->addWidget(rows_[i].heading);
        text->addWidget(rows_[i].info);

        rows_[i].go = new QPushButton(card);
        rows_[i].go->setMinimumWidth(140);
        // The first is the one to start with: bolder, at the same size as the rest.
        if (i == 0) rows_[i].go->setObjectName("welcomeFirst");

        row->addLayout(text, 1);
        row->addWidget(rows_[i].go, 0, Qt::AlignVCenter);
        rows_[i].line = row;
        v->addWidget(card);

        const Step step = steps[i];
        connect(rows_[i].go, &QPushButton::clicked, this, [this, step] {
            requestClose();
            emit stepRequested(step);
        });
    }

    // What the client cannot change: it is the operator's, in the server's
    // own configuration.
    operator_ = new QLabel(content);
    operator_->setObjectName("memberNote");
    operator_->setWordWrap(true);

    v->addSpacing(4);
    v->addWidget(operator_);

    auto* actions = new QHBoxLayout;
    done_ = new QPushButton(content);
    done_->setObjectName("loginPrimary");
    actions->addStretch(1);
    actions->addWidget(done_);

    v->addSpacing(6);
    v->addLayout(actions);
    v->addStretch(1);

    connect(done_, &QPushButton::clicked, this, &OwnerWelcomePage::requestClose);
    retranslate();
}

void OwnerWelcomePage::retranslate() {
    setTitle(tr("label.ownerWelcomeTitle"));
    intro_->setText(tr("label.ownerWelcomeIntro"));

    rows_[0].heading->setText(tr("label.ownerStepTemplateTitle"));
    rows_[0].info->setText(tr("label.ownerStepTemplateInfo"));
    rows_[0].go->setText(tr("button.ownerStepTemplate"));

    rows_[1].heading->setText(tr("label.ownerStepInvitesTitle"));
    rows_[1].info->setText(tr("label.ownerStepInvitesInfo"));
    rows_[1].go->setText(tr("button.ownerStepInvites"));

    rows_[2].heading->setText(tr("label.ownerStepChannelsTitle"));
    rows_[2].info->setText(tr("label.ownerStepChannelsInfo"));
    rows_[2].go->setText(tr("button.ownerStepChannels"));

    rows_[3].heading->setText(tr("label.ownerStepRolesTitle"));
    rows_[3].info->setText(tr("label.ownerStepRolesInfo"));
    rows_[3].go->setText(tr("button.ownerStepRoles"));

    rows_[4].heading->setText(tr("label.ownerStepProfileTitle"));
    rows_[4].info->setText(tr("label.ownerStepProfileInfo"));
    rows_[4].go->setText(tr("button.ownerStepProfile"));

    operator_->setText(tr("label.ownerOperatorNote"));
    done_->setText(tr("button.ownerWelcomeDone"));
}
