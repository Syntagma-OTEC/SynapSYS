#include "src/ui/components/views/UiMessageView.h"

void UiMessageView::resizeEvent(QResizeEvent* event) {
    QListView::resizeEvent(event);
    doItemsLayout();
}
