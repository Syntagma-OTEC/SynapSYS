/**
 * @file RulesView.h
 * @brief The rules channel's page: the rules, numbered, and the bar that agrees to them.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Rules.h"

#include <QDateTime>
#include <QWidget>

class QLabel;
class QPushButton;
class QVBoxLayout;
class QFrame;

/** @brief Shows the rules and asks to agree to them. */
class RulesView : public QWidget {
    Q_OBJECT
public:
    /** @brief Where the reader stands with the rules. */
    enum class Agreement { None, Needed, Agreed };

    explicit RulesView(QWidget* parent = nullptr);

    /** @brief Says they are on their way. */
    void setLoading();

    /** @brief Shows that there are no rules yet. */
    void setEmpty(bool mayEdit);

    /** @brief Shows the rules. */
    void setRules(const synapsys::model::rules::RulesText& text, int version, const QString& updatedBy, const QDateTime& updatedAt);

    /** @brief Says where the reader stands: asked to agree, agreed, or neither (as whoever manages them). */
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
