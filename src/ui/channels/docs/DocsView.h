/**
 * @file DocsView.h
 * @brief What a docs channel shows in the middle: its pages in a tree, and the page open beside it.
 * @author SashexSRB
 *
 * The tree is on the inner left, nested and in its writers' order, with
 * "+ New page" under it; writers drag a page to move it. Beside it is the
 * page open, read, or written in the editor. The bar over the middle and the
 * panel beside it are the controller's.
 */

#pragma once

#include <QStringList>
#include <QVector>
#include <QWidget>

class DocsEditor;
class DocsPageView;
class DocsTree;
class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTreeWidgetItem;

/**
 * @class DocsView
 * @brief A docs channel's tree and page.
 */
class DocsView : public QWidget {
    Q_OBJECT
public:
    /** @brief A page as the tree shows it. */
    struct Row {
        QString id;
        QString parentId;     ///< "0" at the top.
        int position = 0;
        QString title;
        QString editingBy;    ///< Who is editing it, by name; empty for nobody.
    };

    explicit DocsView(QWidget* parent = nullptr);

    /** @brief Shows these pages, the open one still marked. */
    void setRows(const QVector<Row>& rows);

    /** @brief Marks the page open in the tree; empty for none. */
    void setCurrent(const QString& pageId);

    /** @brief Offers "+ New page" and moving pages, or not. */
    void setCanWrite(bool canWrite);

    DocsPageView* page() const { return page_; }
    DocsEditor* editor() const { return editor_; }

    /** @brief The page open, as read. */
    void showPage();

    /** @brief The editor. */
    void showEditor();

    /** @brief Nothing to read yet: no pages at all, or none chosen. */
    void showEmpty(bool noPages);

    /** @brief A page on its way. */
    void showLoading();

    /** @brief Why there is nothing to show. */
    void showProblem(const QString& why);

    /** @brief Scrolls the page so @p y, from its top, is at the top. */
    void scrollPageTo(int y);

    /** @brief Back to the top of the page. */
    void scrollPageToTop();

    /** @return As narrow as the view gets with the pages' column narrowed, as it is once room runs short. */
    QSize minimumSizeHint() const override;

signals:
    /** @brief A page was picked in the tree. */
    void pageActivated(const QString& pageId);

    /** @brief "+ New page", or "New page inside" on @p parentId ("0" for the top). */
    void newPageRequested(const QString& parentId);

    /** @brief A page's menu, wanted at @p globalPos. */
    void pageMenuRequested(const QString& pageId, const QPoint& globalPos);

    /** @brief A page was dragged under @p parentId ("0" for the top), to @p index among what is there without it. */
    void pageMoved(const QString& pageId, const QString& parentId, int index);

protected:
    /** @brief The pages' column at its usual width while there is room, narrower when there is not. */
    void resizeEvent(QResizeEvent* event) override;

private:
    QWidget*        nav_ = nullptr;
    DocsTree*       tree_ = nullptr;
    QPushButton*    newPage_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QScrollArea*    pageScroll_ = nullptr;
    DocsPageView*   page_ = nullptr;
    DocsEditor*     editor_ = nullptr;
    QWidget*        empty_ = nullptr;
    QLabel*         emptyTitle_ = nullptr;
    QLabel*         emptyHint_ = nullptr;
    QLabel*         message_ = nullptr;
    QString         current_;
    bool            canWrite_ = false;
};
