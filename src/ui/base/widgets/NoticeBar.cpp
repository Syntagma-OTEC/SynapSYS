#include "NoticeBar.h"
#include "src/theme/WallpaperSurface.h"

#include <QPushButton>

NoticeBar::NoticeBar(QWidget* parent) : Banner(QStringLiteral("noticeBar"), parent) {
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    later_ = addButton();
    action_ = addButton("primary");
    setLook(synapsys::ui::Tone::Warning, u"shield-alert", 22);

    connect(later_, &QPushButton::clicked, this, &QWidget::hide);
    connect(action_, &QPushButton::clicked, this, [this] {
        hide();
        emit acted();
    });
}

void NoticeBar::showNotice(const QString& title, const QString& body, const QString& action, const QString& later,
                           const QString& key) {
    key_ = key;
    setWords(title, body);
    action_->setText(action);
    later_->setText(later);
    show();
}
