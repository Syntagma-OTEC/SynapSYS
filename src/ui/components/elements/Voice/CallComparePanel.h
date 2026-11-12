/**
 * @file CallComparePanel.h
 * @brief "Compare safety words" beside a DM call's faces (board CallCompare, Phase 17b-1).
 * @author SashexSRB
 *
 * Opened from the call's controls; the other side's call view opens the
 * same panel (one DM control, DmControl::encodeVerifyCall()). They match
 * marks the conversation verified on this side; They differ says not to trust
 * it and changes nothing.
 */

#pragma once

#include <QFrame>
#include <QStringList>

class QLabel;
class QPushButton;

namespace synapsys::ui { class SafetyWordsGrid; }

/**
 * @class CallComparePanel
 * @brief The words, They differ and They match.
 */
class CallComparePanel : public QFrame {
    Q_OBJECT
public:
    explicit CallComparePanel(QWidget* parent = nullptr);

    /**
     * @brief Shows the words for a conversation.
     * @param peerName Who the call is with: shown as text.
     * @param words The eight safety words.
     * @param askedByPeer Whether the other side opened it ("robin wants to compare safety words").
     */
    void open(const QString& peerName, const QStringList& words, bool askedByPeer);

    /** @brief Lays the words out in this many columns: 2 beside the faces, 4 across a narrow call. */
    void setColumns(int columns);

    /** @return Whether "They differ" was said, and the warning shows. */
    bool differs() const { return differs_; }

    /** @return The words shown. */
    QStringList words() const;

signals:
    /** @brief They match: mark the conversation verified. */
    void matched();

    /** @brief Closed after They differ. */
    void closed();

private:
    void showDiffer(bool differ);

    QString peerName_;
    bool askedByPeer_ = false;
    bool differs_ = false;
    QLabel* title_ = nullptr;
    QLabel* text_ = nullptr;
    synapsys::ui::SafetyWordsGrid* grid_ = nullptr;
    QPushButton* differ_ = nullptr;
    QPushButton* match_ = nullptr;
};
