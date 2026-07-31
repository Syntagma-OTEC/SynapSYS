#include "UiMessageView.h"

void UiMessageView::resizeEvent(QResizeEvent* event) {
    QListView::resizeEvent(event);
    doItemsLayout();
}
