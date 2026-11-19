/**
 * @file MemberListController.cpp
 * @brief Implementation of MemberListController.h.
 * @author SashexSRB
 */

#include "MemberListController.h"

#include "src/controllers/sources/MemberSource.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Members/MembersPanel.h"
#include "src/ui/components/views/UsersTreeView.h"

namespace synapsys::controller {

MemberListController::MemberListController(MembersPanel* panel, session::ClientSession* session, QObject* parent)
    : QObject(parent), panel_(panel), session_(session) {
    Q_ASSERT(panel_ && session_);
}

void MemberListController::setSources(MemberSource* home, MemberSource* hub) {
    home_ = home;
    hub_ = hub;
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
    const bool hub = hub_ && session_->currentChannelId() == 0 && session_->currentPlace().kind == model::PlaceKind::HubChannel;
    MemberSource* source = hub ? hub_ : home_;
    if (!source || source == shown_) return;

    disconnect(frameWatch_);
    shown_ = source;
    panel_->list()->setRowsModel(source->model());
    panel_->setFrame(source->frame());
    frameWatch_ = connect(source, &MemberSource::frameChanged, this, [this] {
        if (panel_ && shown_) panel_->setFrame(shown_->frame());
    });
}

}
