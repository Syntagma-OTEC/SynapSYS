/**
 * @file HubMessageSource.h
 * @brief A hub channel's posts as a MessageSource: signed acts through HubController.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/hub/HubController.h"
#include "src/controllers/sources/MentionCodec.h"
#include "src/controllers/sources/MessageSource.h"
#include "src/model/Message.h"
#include "src/ui/chat/UiMessageDelegate.h"

#include <memory>

class QTimer;
class UiMessageModel;

namespace synapsys::network { class AttachmentTransfer; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageMenuRules;
    class SendWaitGate;

    /** The open hub channel's posts and the open thread's replies, drawn as rows through one directory of whom and what their numbers name. */
    class HubMessageSource : public MessageSource, public MentionCodec {
        Q_OBJECT
    public:
        HubMessageSource(HubController* hubs, ui::IUserPrompts* prompts, QObject* parent = nullptr);
        ~HubMessageSource() override;

        void setTransfer(network::AttachmentTransfer* transfer) { transfer_ = transfer; }

        UiMessageModel* rows() const { return rows_; }
        UiMessageModel* threadRows() const { return threadRows_; }
        std::shared_ptr<MessageMenuRules> menuRules() const { return rules_; }

        /** @brief A delegate drawing its rows: the hub's look, authors, send lines and clicks. */
        void bindRows(UiMessageDelegate* delegate, bool inThread);

        /** @return The explanation "Why?" opens for a quiet row. */
        QString whyText(const QString& rowId) const { return quietWhy_.value(rowId); }

        static bool waitShown(const hubwire::WaitingOp& op, qint64 nowMs);
        static Outcome outcomeOf(HubController::ActError result);
        static QString errorText(const QString& word);

        /** @return @p body with the file tokens of @p oldText it lacks put back (an edit keeps its files, never adds). */
        static QString keepTokens(const QString& oldText, const QString& body);

        Outcome send(const QString& where, const QString& content, const QList<ComposerAttachments*>& trays) override;
        Outcome edit(const QString& messageId, const QString& where, const QString& content) override;
        Outcome remove(const QString& messageId, const QString& where) override;
        Outcome react(const QString& messageId, const QString& key, bool on) override;
        void loadOlder() override;
        Question removeQuestion(const QModelIndex& row) const override;
        QString uploadTarget() const override;
        qint64 maxFileBytes(qint64 home) const override;
        QString target(bool thread) const override { return thread ? hubs_->openThreadRoot() : hubs_->openChannel(); }
        quint64 selfNumber(quint64) const override { return self(); }
        bool editable(const QModelIndex& row) const override;
        MentionCodec* mentions() override { return this; }
        std::optional<Prompt> prompt(bool thread, qint64 home) const override;

        QStringList candidates() const override;
        QString label(const QString& name) const override;
        QPixmap picture(const QString& name) const override;
        QStringList channels() const override;
        QString encode(const QString& typed) const override;
        QString typed(const QString& body) const override;

    signals:
        void cardWanted(const QString& fp, const QString& userId, const QRect& anchor);
        void channelWanted(const QString& channelId);
        void linkWanted(const QString& href, const QString& words);

        /** @brief The channel's rows were drawn anew. */
        void rowsShown();

    private:
        friend class HubMenuRules;

        /** @brief Whom a model number (an author or a mention) names. */
        struct Person { QString fp; QString userId; };

        quint64 self() const;
        void refreshSoon();
        void refresh();
        void refreshPost(qint64 seq, bool added);
        void refreshThread();
        void clear();
        void showNames();

        quint64 authorOf(const QString& hubKey, const QString& fp, const QString& userId, bool* added = nullptr);
        model::Message messageFor(const QString& hubKey, const hubwire::Post& post, hubwire::Check check);
        QString showMentions(const QString& hubKey, const QString& words);
        void buildMentionNames() const;
        QList<model::Message> waitingRows(const QString& hubKey, const QVector<hubwire::WaitingOp>& waiting, qint64 nowMs);
        void registerFiles(const QString& hubKey, const QVector<hubwire::FileRef>& files);
        UiMessageDelegate::HubRules rulesFor(const QModelIndex& index, bool inThread) const;

        HubController* hubs_;
        ui::IUserPrompts* prompts_;
        network::AttachmentTransfer* transfer_ = nullptr;
        UiMessageModel* rows_;
        UiMessageModel* threadRows_;
        UiMessageDelegate* rowsDelegate_ = nullptr;
        UiMessageDelegate* threadDelegate_ = nullptr;
        std::shared_ptr<MessageMenuRules> rules_;
        QTimer* soon_;
        SendWaitGate* waitGate_;
        bool waitingShown_ = false;   ///< Waiting rows are under the posts.

        QHash<quint64, UiMessageDelegate::RemoteAuthor> authors_;
        QHash<quint64, Person> persons_;        ///< Model number -> whom it names.
        QHash<quint64, QString> names_;         ///< The models' usernames by number.
        QHash<quint64, QString> shown_;         ///< The models' shown names by number.
        QHash<quint64, synapsys::ui::ServerFace> servers_;   ///< Another server's mentioned people's servers by number, for pills.
        QHash<quint64, QString> typed_;         ///< Model number -> how it is typed ("@ada@basalt", "#lobby").
        QHash<quint64, QString> channelOf_;     ///< Channel number -> the hub channel's id.
        QHash<QString, QString> channelNames_;  ///< The models' channel names by number.
        QHash<quint64, QString> blockKeys_;     ///< Model number -> BlockedUsers key.
        QHash<QString, QString> quietWhy_;      ///< Quiet row id -> its explanation.
        bool namesGrew_ = false;                ///< messageFor() named someone new.

        mutable bool mentionsStale_ = true;
        mutable QStringList mentionNames_;                        ///< As offered: "ada" (here), "kai@basalt" (elsewhere).
        mutable QHash<QString, QString> mentionLabels_;           ///< Offered name -> shown name.
        mutable QHash<QString, QString> mentionPictures_;         ///< Offered name -> picture hash.
        mutable QVector<QPair<QString, QString>> mentionTokens_;  ///< Offered name -> token.
        mutable QVector<QPair<QString, QString>> channelTokens_;  ///< Channel name -> token.
    };

}
