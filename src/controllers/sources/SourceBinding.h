#pragma once

#include <QObject>
#include <QPointer>

#include <memory>

namespace synapsys::controller {

    /** A view's one source: its connections go through context(), so a swap drops every one made for the old source. */
    template <class Source>
    class SourceBinding {
    public:
        Source* get() const { return source_; }
        Source* operator->() const { return source_; }
        explicit operator bool() const { return source_ != nullptr; }

        void set(Source* source) {
            context_.reset(source ? new QObject : nullptr);
            source_ = source;
        }

        QObject* context() const { return context_.get(); }

    private:
        QPointer<Source> source_;
        std::unique_ptr<QObject> context_;
    };

}
