#include "PageStack.h"

#include "src/ui/Transitions.h"

#include <QApplication>
#include <QStackedWidget>

using synapsys::ui::Page;
using synapsys::ui::PageStack;

PageStack::PageStack(QStackedWidget* host)
    : QObject(host), host_(host), base_(host->currentWidget()) {}

void PageStack::setBase(QWidget* base) {
    base_ = base;
    if (entries_.isEmpty() && base_ && host_->currentWidget() != base_) {
        CrossFade fade(host_);
        host_->setCurrentWidget(base_);
    }
}

void PageStack::open(Page* page) {
    if (!page) return;

    if (find(page->key())) {
        page->deleteLater();
        raise(page->key());
        return;
    }

    // Under a pinned page, out of sight until it has gone.
    if (pinned_) {
        int under = entries_.size();
        for (int i = 0; i < entries_.size(); ++i)
            if (entries_[i].page == pinned_) { under = i; break; }
        entries_.insert(under, { page, page, nullptr });
        host_->addWidget(page);
        connect(page, &Page::closeRequested, this, [this, page] { close(page); });
        connect(page, &QObject::destroyed, this, &PageStack::forget);
        return;
    }

    entries_.append({ page, page, QApplication::focusWidget() });
    host_->addWidget(page);
    connect(page, &Page::closeRequested, this, [this, page] { close(page); });
    // A page that deletes itself, rather than being closed here, still leaves.
    connect(page, &QObject::destroyed, this, &PageStack::forget);

    showTop();
    focusInto(page);
    emit topChanged(page);
}

bool PageStack::raise(const QString& key) {
    Page* page = find(key);
    if (!page) return false;

    // Under a pinned page it stays where it is, out of sight.
    if (pinned_ && page != pinned_) return true;

    if (page != top()) {
        for (int i = 0; i < entries_.size(); ++i) {
            if (entries_[i].page == page) {
                entries_.append(entries_.takeAt(i));
                break;
            }
        }

        showTop();
        focusInto(page);
        emit topChanged(page);
    }
    return true;
}

void PageStack::openPinned(Page* page) {
    if (!page) return;

    // Opened first, then pinned: open() puts it on top like any other.
    pinned_ = nullptr;
    open(page);
    if (find(page->key()) == page) pinned_ = page;
}

Page* PageStack::find(const QString& key) const {
    for (const Entry& e : entries_)
        if (e.page && e.page->key() == key) return e.page;
    return nullptr;
}

Page* PageStack::top() const {
    for (int i = entries_.size() - 1; i >= 0; --i)
        if (entries_[i].page) return entries_[i].page;
    return nullptr;
}

bool PageStack::close(Page* page, bool force) {
    int index = -1;
    for (int i = 0; i < entries_.size(); ++i)
        if (entries_[i].page == page) { index = i; break; }

    if (index < 0) return false;
    if (!force && !page->canClose()) return false;

    const bool wasTop = page == top();
    const Entry entry = entries_.takeAt(index);
    disconnect(page, nullptr, this, nullptr);
    if (page == pinned_) pinned_ = nullptr;

    // What was under it first, so the stacked widget never passes through
    // whichever page it would pick by itself.
    if (wasTop) showTop();
    host_->removeWidget(page);
    page->hide();
    page->deleteLater();

    if (wasTop) {
        if (entry.focusBefore && entry.focusBefore->isVisible()) entry.focusBefore->setFocus(Qt::OtherFocusReason);
        else if (Page* now = top()) focusInto(now);
        emit topChanged(top());
    }
    return true;
}

void PageStack::closeAll(Scope scope) {
    for (int i = entries_.size() - 1; i >= 0; --i) {
        if (i >= entries_.size()) continue;
        Page* page = entries_[i].page;
        if (page && page->scope() == scope) close(page, true);
    }
}

void PageStack::showTop() {
    QWidget* next = top() ? static_cast<QWidget*>(top()) : base_.data();
    if (!next || next == host_->currentWidget()) return;

    // The old page fades into the new one rather than being cut to it.
    CrossFade fade(host_);
    host_->setCurrentWidget(next);
}

void PageStack::forget(QObject* gone) {
    // Still non-null here, since destroyed() comes before the page's guards
    // are cleared, and no longer a Page, so compared as a QObject.
    const auto isGone = [gone](const Entry& e) { return e.page.isNull() || e.identity == gone; };
    const bool wasTop = !entries_.isEmpty() && isGone(entries_.last());
    entries_.removeIf(isGone);
    if (static_cast<QObject*>(pinned_.data()) == gone) pinned_ = nullptr;

    showTop();
    if (wasTop) {
        if (Page* now = top()) focusInto(now);
        emit topChanged(top());
    }
}

void PageStack::focusInto(Page* page) {
    if (QWidget* chosen = page->initialFocus()) {
        chosen->setFocus(Qt::OtherFocusReason);
        return;
    }

    // The first control in tab order, as Tab would reach it.
    QWidget* w = page;
    for (int guard = 0; guard < 10000; ++guard) {
        w = w->nextInFocusChain();
        if (!w || w == page) break;
        if (page->isAncestorOf(w) && w->isVisibleTo(page) && w->isEnabled() && (w->focusPolicy() & Qt::TabFocus)) {
            w->setFocus(Qt::TabFocusReason);
            return;
        }
    }

    page->setFocus(Qt::OtherFocusReason);
}
