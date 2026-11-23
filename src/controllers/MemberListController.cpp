/**
 * @file MemberListController.cpp
 * @brief Implementation of MemberListController.h.
 * @author SashexSRB
 */

#include "MemberListController.h"

#include "src/controllers/sources/ChannelSource.h"
#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/MemberSource.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Members/MembersPanel.h"
#include "src/ui/components/views/UsersTreeView.h"

namespace synapsys::controller {

MemberListController::MemberListController(MembersPanel* panel, session::ClientSession* session, QObject* parent)
    : QObject(parent), panel_(panel), session_(session) {
    Q_ASSERT(panel_ && session_);
}

void MemberListController::setSources(MemberSource* home, const ChannelSources* channels) {
    home_ = home;
    channels_ = channels;
    follow();
}

void MemberListController::connectSignals() {
    UsersTreeView* list = panel_->list();
    connect(list, &UsersTreeView::memberClicked, this, [this](const QModelIndex& row, const QRect& rowRect) {
        if (shown_) shown_->openCard(row, rowRect);
    });
    connect(list, &UsersTreeView::memberMenuRequested, this, [this](const QModelIndex& row, const QPoint& at) {
        if (shown_) shown_->openMenu(row, at);
    });
    connect(panel_, &MembersPanel::actionClicked, this, [this] { if (shown_) shown_->act(); });

    connect(session_, &session::ClientSession::currentChannelChanged, this, &MemberListController::follow);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, &MemberListController::follow);
    connect(session_, &session::ClientSession::placeChanged, this, &MemberListController::follow);
    connect(session_, &session::ClientSession::cleared, this, &MemberListController::follow);
}

void MemberListController::follow() {
    if (!panel_) return;  // the window closing
    const ChannelSource* channel = channels_ ? channels_->current() : nullptr;
    MemberSource* source = channel && channel->members() ? channel->members() : home_;
    if (!source || source == shown_.get()) return;

    shown_.set(source);
    panel_->list()->setRowsModel(source->model());
    panel_->setFrame(source->frame());
    connect(source, &MemberSource::frameChanged, shown_.context(), [this] {
        if (panel_ && shown_) panel_->setFrame(shown_->frame());
    });
}

}
