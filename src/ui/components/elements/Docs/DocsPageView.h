/**
 * @file DocsPageView.h
 * @brief A docs page as it reads: its title, who last edited it, its words, and its pictures, videos and files among them.
 * @author SashexSRB
 *
 * The words are Markdown, drawn the way a message's are (MessageDocument);
 * a row of the page's files sits wherever its words place one
 * (content/DocsText.h). Text can be selected across the page and copied. A
 * link is handed to whoever shows the page, as is a picture, a video or a
 * file that is clicked: nothing here opens anything itself.
 */

#pragma once

#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/content/DocsText.h"
#include "src/content/MessageMarkup.h"

#include <QSet>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QMenu;

#include <optional>
#include <vector>

/**
 * @class DocsPageView
 * @brief Lays out and draws one page, as tall as it needs; put it in a scroll area.
 */
class DocsPageView : public QWidget {
    Q_OBJECT
public:
    /** @brief What a page shows, its words already opened. */
    struct Content {
        QString title;
        QString meta;          ///< "Last edited by … · version N"; empty for none.
        QString body;          ///< Markdown.
        QStringList media;     ///< The tokens of its files.
        QString footerTitle;   ///< Over the footer, quietly.
        QString footer;        ///< Markdown under a line, apart from the words: the pages linking here.
    };

    /** @brief A heading of the page, for its outline. */
    struct Heading {
        int level = 1;
        QString text;
        int y = 0;             ///< Where it is, from the page's top.
    };

    /** @brief Text a comment or a suggestion is about, marked: where in which stretch, and how far. */
    struct Highlight {
        QString id;
        int block = -1;
        int from = 0;
        int length = 0;
        bool suggestion = false;
    };

    /** @brief Text selected to comment on: its stretch, where it starts, and the text. */
    struct Anchor {
        int block = -1;
        int from = 0;
        QString quote;
    };

    explicit DocsPageView(QWidget* parent = nullptr);

    /** @brief Shows a page, from its top, nothing selected. */
    void setContent(const Content& content);

    /** @return What it shows. */
    const Content& content() const { return content_; }

    /** @brief Names for the people and channels its words mention. */
    void setNames(const MessageDocument::NameForId& people, const MessageDocument::NameForId& channels);

    /** @return Its headings, levels 1 to 3, in order. */
    const QVector<Heading>& headings() const { return headings_; }

    /** @return The text selected, blocks apart by a blank line; empty for none. */
    QString selectedText() const;

    /** @brief Selects all of its words. */
    void selectAll();

    /** @brief Marks the text comments and suggestions are about. */
    void setHighlights(const QVector<Highlight>& highlights);

    /**
     * @brief What selected text offers besides copying: a comment, if @p comment; and when @p suggesting, a
     *        suggested change too, offered as soon as text is selected.
     */
    void setCommenting(bool comment, bool suggesting);

    /** @return Each stretch's text as shown; empty for rows of files and for the footer. */
    QStringList blockTexts() const;

    /** @return How far from the page's top @p position of stretch @p block is; -1 for none. */
    int yOf(int block, int position) const;

signals:
    /** @brief A link was clicked; where it goes, and what it says. */
    void linkActivated(const QString& href, const QString& text);

    /** @brief A picture was clicked: every picture of the page, and which. */
    void pictureActivated(const QVector<synapsys::utils::MessageMarkup::Attachment>& pictures, int index);

    /** @brief A video was clicked. */
    void videoActivated(const synapsys::utils::MessageMarkup::FileAttachment& video,
                        const synapsys::utils::MessageMarkup::Attachment& poster);

    /** @brief A file was clicked. */
    void fileActivated(const synapsys::utils::MessageMarkup::FileAttachment& file);

    /** @brief The headings changed: others, or other words; not merely moved by a new width. */
    void headingsChanged();

    /** @brief Comment on, or suggest a change to, the text selected. */
    void commentRequested(const DocsPageView::Anchor& anchor);
    void suggestRequested(const DocsPageView::Anchor& anchor);

    /** @brief Marked text was clicked: the comment or suggestion it is for. */
    void highlightActivated(const QString& id);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    /** @brief One of the page's files, placed. */
    struct Item {
        synapsys::utils::docs::Media media;
        bool missing = false;  ///< Its key names no file of the page.
        QString caption;
        QRect box;             ///< The picture, the poster or the card.
        QRect captionBox;
    };

    /** @brief A stretch of the page, placed. */
    struct Block {
        synapsys::utils::docs::Block::Kind kind = synapsys::utils::docs::Block::Kind::Markdown;
        MessageDocument::Built built;
        QSet<int> revealed;
        QVector<Item> items;
        bool footer = false;   ///< Under the line, not the page's own words.
        int top = 0;
        int height = 0;
    };

    /** @brief A place in the words: which block, and which character in it. */
    struct Mark {
        int block = -1;
        int position = 0;
        bool operator<(const Mark& o) const { return block != o.block ? block < o.block : position < o.position; }
        bool operator==(const Mark& o) const { return block == o.block && position == o.position; }
    };

    /** @brief Builds the blocks from the content, at no width yet. */
    void rebuild();

    /** @brief Places everything at the current width. */
    void relayout();

    /** @return How tall a row of files is at @p width, its items placed from @p top. */
    int layoutRow(Block& block, int left, int top, int width) const;

    /** @brief Draws one file of a row. */
    void paintItem(QPainter& p, const Item& item) const;

    /** @return The style the words are drawn in, from the palette. */
    MessageDocument::Style style() const;

    /** @return Where @p pos is in the words: the nearest character of the nearest block of words. */
    Mark markAt(const QPoint& pos) const;

    /** @return The block of words under @p pos; -1 for none. */
    int textBlockAt(const QPoint& pos) const;

    /** @return The file under @p pos, as block and item; {-1, -1} for none. */
    QPair<int, int> itemAt(const QPoint& pos) const;

    /** @brief Hands on a click on a file. */
    void activate(const Item& item);

    /** @return The selection's ends, in order. */
    QPair<Mark, Mark> ordered() const;

    /** @return The selection, when it is text of one stretch of the page's own words; nothing otherwise. */
    std::optional<Anchor> selectionAnchor() const;

    /** @brief Adds Comment and, when suggesting, Suggest a change to @p menu, for @p anchor. */
    void addCommentActions(QMenu* menu, const Anchor& anchor);

    Content content_;
    MessageDocument::NameForId people_;
    MessageDocument::NameForId channels_;
    QVector<synapsys::utils::docs::Media> media_;
    /** @brief The page's stretches; a vector of its own, since a built document moves but does not copy. */
    std::vector<Block> blocks_;
    QVector<Heading> headings_;

    QRect titleBox_;
    QRect metaBox_;
    QRect footerRule_;
    QRect footerTitleBox_;
    int laidOutWidth_ = -1;
    int contentHeight_ = 0;

    QVector<Highlight> highlights_;
    bool canComment_ = false;
    bool suggesting_ = false;

    Mark anchor_;
    Mark focus_;
    bool selecting_ = false;
    QPoint pressedAt_;
};
