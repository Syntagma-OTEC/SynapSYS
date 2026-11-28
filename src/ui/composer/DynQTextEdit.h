/**
 * @file DynQTextEdit.h
 * @brief The message composer: grows with its content and handles emoji input.
 * @author SashexSRB
 */

#pragma once

#include <QHash>

#include <QTextEdit>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QLabel>
#include <QPushButton>
#include <QTextCursor>
#include <QToolButton>
#include <QJsonArray>

#include <functional>

class AttachmentTray;
class QFrame;
class EmojiPicker;
class QListWidget;
class CommandPopup;
class MarkdownHighlighter;

/** @brief A text edit that resizes to its content and expands `:shortcodes:`. */
class DynQTextEdit : public QTextEdit {
    Q_OBJECT

public:
    /** @brief Builds the composer with its emoji button and edit banner. */
    explicit DynQTextEdit(QWidget* parent = nullptr);

    /** @brief Inserts an emoji at the cursor, enlarged relative to the text. */
    void insertEmoji(const QString &glyph);

    /** @brief Inserts one of the server's emoji at the cursor, shown as its picture. */
    void insertCustomEmoji(quint64 id, const QString &name);

    /** @brief What was typed, as text: each of the server's emoji shown as a picture is its :name: again. */
    QString typedText() const;

    /** @brief Shows each :name: of the server's emoji in the text as its picture, but in code. */
    void showCustomEmoji();

    /** @brief Shows or hides the "editing a message" banner. */
    void setEditingIndicatorVisible(bool visible);

    /** @brief Shows or hides the "replying to" banner. @p author: Who is being replied to; empty to hide it. */
    void setReplyIndicator(const QString& author, bool offerMention = false);

    /** @brief Whether the reply being written should mention the parent's author. @return true if the switch is offered and on. */
    bool replyMentionEnabled() const;

    /**
     * @brief Supplies the names the @ autocomplete offers.
     *
     * Asked each time the popup opens, so the list is never stale. Returning
     * nothing, as in a DM, keeps the popup closed.
     *
     * @param provider Returns the names to offer.
     */
    void setMentionCandidateProvider(std::function<QStringList()> provider);

    /** @brief Supplies the channel names the # autocomplete offers. */
    void setChannelCandidateProvider(std::function<QStringList()> provider);

    /** @brief Supplies each row's picture: a person's by name, a channel's kind for "#name". */
    void setMentionAvatarProvider(std::function<QPixmap(const QString&)> provider);

    /** @brief Supplies the name each username is shown by, when it is another. */
    void setMentionLabelProvider(std::function<QString(const QString&)> provider);

    /** @brief Supplies the commands the "/" list offers, for a message that starts with one. */
    void setCommandProvider(std::function<QJsonArray()> provider);

    /** @brief The commands may have changed: an open list shows them again. */
    void refreshCommands();

    /** @brief The row of images waiting to be sent, above the text. @return The tray, owned by the composer. */
    AttachmentTray* attachmentTray() const { return tray_; }

    /** @brief Shows or hides the tray, making room for it. */
    void refreshAttachmentTray();

    /** @brief Shows the preview card for the link being written, above the text. @p thumb: Its picture, null for none. */
    void setLinkPreview(const QString& site, const QString& title, const QPixmap& thumb);

    /** @brief Takes the preview card away. */
    void clearLinkPreview();

    /** @brief Offers or withholds attaching, such as while a message is being edited. */
    void setAttachmentsEnabled(bool enabled);

    /** @brief The line on the right of the composer, before its buttons; empty for none. */
    void setCapLine(const QString& text, bool warn = false);

    /** @return The line set by setCapLine(); empty for none. */
    QString capLine() const;

    /** @brief Offers or withholds the GIF picker, as in a personal notebook, where nothing is sent anywhere. */
    void setGifEnabled(bool enabled);

    /** @return The attach button, what a menu of its own hangs from. */
    QWidget* attachButton() const;

    /** @brief Puts text in that was not typed, such as a draft coming back. */
    void setTextQuietly(const QString& text);

    /** @return Whether the text is being put in by setTextQuietly() rather than typed. */
    bool isSettingTextQuietly() const { return settingQuietly_; }

    /** @return The box's height with one line of text: what stands in its place matches it. */
    int oneLineHeight() const;

signals:
    /** @brief A command was picked from the "/" list; the composer is empty again. */
    void commandChosen(const QString& name);

    /** @brief Return was pressed without a modifier, meaning send. */
    void enterPressed();

    /** @brief Up was pressed with nothing written: the last message sent is to be edited. */
    void editLastRequested();

    /** @brief The composer changed height, so the layout should follow. */
    void geometryAdjusted();

    /** @brief The emoji button was clicked. */
    void emojiButtonClicked(QWidget* anchor);

    /** @brief Escape was pressed, meaning cancel an in-progress edit. */
    void escapePressed();

    /** @brief The banner's close button was clicked. */
    void bannerDismissed();

    /** @brief The link preview card's close button was clicked. */
    void linkPreviewDismissed();

    /** @brief The attach button was clicked. */
    void attachButtonClicked();

    /** @brief The GIF button was clicked. */
    void gifButtonClicked(QWidget* anchor);

    /** @brief Files were pasted or dropped in. */
    void filesOffered(const QStringList& paths);

    /** @brief An image was pasted in, as data rather than a file. */
    void imageDataOffered(const QByteArray& bytes, const QString& name);

protected:
    /** @brief Turns Return and Escape into signals, and passes the rest on. */
    void keyPressEvent(QKeyEvent* e) override;

    /** @brief Repositions the emoji button and the banner. */
    void resizeEvent(QResizeEvent* e) override;

    /** @brief Re-colours the Markdown styling when the theme changes. */
    void changeEvent(QEvent* e) override;

    /** @brief Whether a paste or drop is something to take: text, files or an image. @return true if it can be taken. */
    bool canInsertFromMimeData(const QMimeData* source) const override;

    /** @brief Takes files and images as attachments, and text as text. */
    void insertFromMimeData(const QMimeData* source) override;

    /** @brief Copies as typedText() does: the server's emoji by their :name:. */
    QMimeData* createMimeDataFromSelection() const override;

    /**
     * @brief Keeps Tab in the composer while the autocomplete is open, so it picks a name.
     *
     * Tab otherwise moves focus, and Qt does that before the key reaches the
     * popup's handling.
     *
     * @param next Direction of the move.
     * @return false while the popup is open.
     */
    bool focusNextPrevChild(bool next) override;

    /** @brief The height the current content needs, and no particular width. @return The suggested size. */
    QSize sizeHint() const override;

    /** @brief The smallest the composer may shrink to: the height its content needs, and a narrow width. @return The minimum size. */
    QSize minimumSizeHint() const override;

private slots:
    /** @brief Replaces a completed `:shortcode:` before the cursor with its emoji. */
    void checkForShortcodeCompletion();

    /** @brief Opens, filters or closes the @ autocomplete for the word at the cursor. */
    void updateMentionPopup();

    /** @brief Calls updateMentionPopup() when the text or cursor changed what it would show. */
    void mentionContextChanged();

private:
    /** @brief See isSettingTextQuietly(). */
    bool settingQuietly_ = false;

    /** @brief Inserts an emoji at a given cursor position. */
    void insertEmojiAt(QTextCursor cursor, const QString &glyph);

    /** @brief Puts the server's emoji @p id where @p cursor's selection is, or at it. */
    void insertCustomEmojiAt(QTextCursor cursor, quint64 id, const QString &name);

    /** @return The text from @p from to @p to, the server's emoji by their :name:. */
    QString textBetween(int from, int to) const;

    /** @return Whether document position @p position is between backticks, where :name: is only text. */
    bool inCode(int position) const;

    /** @brief The formatting ordinary typed text uses. @return The character format to restore after an emoji. */
    QTextCharFormat normalCharFormat() const;

    /** @brief The button that opens the emoji picker. */
    QPushButton* emojiButton = nullptr;

    /** @brief The emoji picker, created on first use. */
    EmojiPicker* emojiPicker = nullptr;

    /** @brief Opens the file picker for images; left of the text. */
    QToolButton* attachButton_ = nullptr;

    /** @brief Opens the GIF picker; beside the emoji button. */
    QToolButton* gifButton_ = nullptr;
    QLabel* capLine_ = nullptr;   ///< setCapLine(): before the GIF and emoji buttons; hidden when empty.

    /** @brief Sets the GIF button's icon, in the palette's colours. */
    void applyGifIcon();

    /** @brief The images waiting to be sent, between the banner and the text. */
    AttachmentTray* tray_ = nullptr;

    /** @brief Whether the tray is showing, and so takes up room. */
    bool trayShown() const;

    /** @brief The link preview card, between the tray and the text. */
    QFrame* previewBar_ = nullptr;
    QLabel* previewThumb_ = nullptr;
    QLabel* previewSite_ = nullptr;
    QLabel* previewTitle_ = nullptr;
    QToolButton* previewClose_ = nullptr;

    /** @brief Whether the preview card is showing, tracked for the same reason as the banner. */
    bool previewShown_ = false;

    /** @brief The card's title in full, elided to the card's width whenever it is laid out. */
    QString previewTitleText_;

    /** @brief Height reserved for the preview card, in pixels. */
    static constexpr int kLinkPreviewHeight = 46;

    /** @return Room above the text taken by the banner, the tray and the preview card. */
    int overlayHeight() const;

    /** @brief One of the composer's glyphs, in the palette's text colour. @return The icon, redone whenever the palette changes. */
    QIcon glyphIcon(const QString& resource) const;

    /** @brief Edge of the composer's glyph icons, emoji and attach alike. */
    static constexpr int kGlyphSize = 22;

    /** @brief The "editing a message" banner above the input. */
    QLabel* editBanner = nullptr;

    /** @brief Closes the banner, cancelling the edit or reply it announces. */
    QToolButton* bannerClose = nullptr;

    /** @brief Who is being replied to, empty when not replying. */
    QString replyAuthor_;

    /** @brief The banner's "@ ON / @ OFF" switch for mentioning the parent's author. */
    QToolButton* replyMentionToggle = nullptr;

    /** @brief Whether the switch is offered for the current reply. */
    bool replyMentionOffered_ = false;

    /** @brief Whether the banner is showing, for an edit or a reply. @return true if it takes up room. */
    bool bannerShown() const { return editing_ || !replyAuthor_.isEmpty(); }

    /** @brief Puts the banner's text and visibility in line with the current state. */
    void refreshBanner();

    /** @brief The @ autocomplete list, a child of the window so it can sit above the composer. */
    QListWidget* mentionPopup_ = nullptr;

    /** @brief The "/" list; see setCommandProvider(). */
    CommandPopup* commandPopup_ = nullptr;

    /** @brief See setCommandProvider(). */
    std::function<QJsonArray()> commandCandidates_;

    /** @brief Shows, filters or closes the "/" list; @return whether it is open. */
    bool updateCommandPopup();

    /** @brief Picks the command chosen in the "/" list. */
    void acceptCommand();

    /** @brief Where the '@' or '#' being completed sits in the document, -1 when none. */
    int mentionStart_ = -1;

    /** @brief Which is being completed: '@' for a person, '#' for a channel. */
    QChar mentionTrigger_;

    /** @brief See setChannelCandidateProvider(). */
    std::function<QStringList()> channelCandidates_;

    /** @brief See setMentionAvatarProvider(). */
    std::function<QPixmap(const QString&)> mentionAvatar_;

    /** @brief See setMentionLabelProvider(). */
    std::function<QString(const QString&)> mentionLabel_;

    /** @brief Supplies the names to offer; see setMentionCandidateProvider(). */
    std::function<QStringList()> mentionCandidates_;

    /** @brief What updateMentionPopup() last ran for; see mentionContextChanged(). */
    QString lastMentionContext_;

    /** @brief The words of each label searched, split once rather than per keystroke. */
    QHash<QString, QStringList> labelWords_;

    /** @brief Most labels kept split before labelWords_ starts over. */
    static constexpr int kMaxLabelWords = 4096;

    /** @brief Styles the Markdown as it is typed; owned by the document. */
    MarkdownHighlighter* highlighter_ = nullptr;

    /** @brief Hands the current palette's colours to the highlighter. */
    void applyHighlighterColours();

    /** @brief Replaces the word being completed with the chosen name. */
    void acceptMention();

    /** @brief Closes the autocomplete. */
    void hideMentionPopup();

    /** @brief Places the autocomplete just above the composer's top-left corner. */
    void positionMentionPopup();

    /**
     * @brief Whether an edit is in progress.
     *
     * Tracked rather than read back from the banner: a child of a widget that
     * has not been shown yet reports itself invisible, so asking the banner
     * gives the wrong answer during construction.
     */
    bool editing_ = false;

    /** @brief Height reserved for the edit banner, in pixels. */
    static constexpr int kEditBannerHeight = 22;

    /** @brief Breathing room between the emoji button and the right-hand edge. */
    static constexpr int kEmojiGap = 4;

    /** @brief The box's height before any text makes it grow. */
    static constexpr int kCollapsedHeight = 48;

    static constexpr int kTextPad = 12;   ///< Above and below the text, together.

    /** @brief The narrowest the box gets: its buttons, and a few words beside them. */
    static constexpr int kMinimumWidth = 200;

    /** @brief Places the emoji button and banner, and reserves room for them. */
    void layoutOverlays();

    /** @brief Guards against re-entrant textChanged firing during our own edits. */
    bool suppressShortcodeCheck = false;
};