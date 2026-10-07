/**
 * @file RulesView.h
 * @brief The rules channel's page: the rules, numbered, and the bar that agrees to them.
 * @author SashexSRB
 *
 * A title, an introduction, and one card per rule with its number, title and
 * explanation; under them which version this is and who saved it. Along the
 * foot, for whoever has to, "I have read and agree"; once they have, that
 * they did.
 */

#pragma once

#include "src/model/Rules.h"

#include <QDateTime>
#include <QWidget>

class QLabel;
class QPushButton;
class QVBoxLayout;
class QFrame;

/**
 * @class RulesView
 * @brief Shows the rules and asks to agree to them.
 */
class RulesView : public QWidget {
    Q_OBJECT
public:
    /** @brief Where the reader stands with the rules. */
    enum class Agreement { None, Needed, Agreed };

    explicit RulesView(QWidget* parent = nullptr);

    /** @brief Says they are on their way. */
    void setLoading();

    /**
     * @brief Shows that there are no rules yet.
     * @param mayEdit Whether the reader may write them.
     */
    void setEmpty(bool mayEdit);

    /**
     * @brief Shows the rules.
     * @param version Which version they are.
     * @param updatedBy Who saved it, by name.
     * @param updatedAt When.
     */
    void setRules(const synapsys::model::rules::RulesText& text, int version, const QString& updatedBy, const QDateTime& updatedAt);

    /**
     * @brief Says where the reader stands: asked to agree, agreed, or neither (as whoever manages them).
     * @param version The version agreed to, for Agreed.
     */
    void setAgreement(Agreement agreement, int version = 0);

signals:
    /** @brief "I have read and agree" was clicked. */
    void agreeRequested();

protected:
    /** @brief Re-reads its words after a language switch. */
    void changeEvent(QEvent* event) override;

private:
    /** @brief Takes away every rule card. */
    void clearCards();

    QLabel*      title_ = nullptr;
    QLabel*      intro_ = nullptr;
    QVBoxLayout* cards_ = nullptr;
    QLabel*      version_ = nullptr;
    QFrame*      bar_ = nullptr;
    QLabel*      barText_ = nullptr;
    QPushButton* agree_ = nullptr;
    Agreement    agreement_ = Agreement::None;
    int          agreedVersion_ = 0;
};
