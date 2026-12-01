#include "ui/widget/widget.hpp"
#include "lvgl/lvgl.h"

#include "widget_backend.hpp"
#include "widget_state.hpp"

namespace ui
{
    Widget::Widget(std::shared_ptr<WidgetBackend> backend)
    {
        if (!backend)
            throw std::invalid_argument("Widget backend is null");

        NativeWidget object = backend->CreateRoot();
        if (!object)
            throw std::runtime_error("Failed to create root widget");

        try
        {
            state_ = std::make_shared<WidgetState>(backend, object);
        }
        catch (...)
        {
            backend->Deleta(object);
            throw;
        }
    }

    Widget::Widget(Widget &parent)
        : Widget(parent, WidgetType::Object)
    {
    }

    Widget::Widget(Widget &parent, WidgetType type)
    {
        if (!parent.state_ || !parent.state_->Valid())
            throw std::invalid_argument("Parent widget is invalid");

        auto backend = parent.state_->Backend();
        if (!backend)
            throw std::runtime_error("WIdget backend is unavailable");

        NativeWidget object = backend->Create(type, parent.state_->Object());
        if (!object)
            throw std::runtime_error("Failed to create native widget");

        try
        {
            state_ = std::make_shared<WidgetState>(backend, object);
            parent.state_->AddChild(state_);
        }
        catch (...)
        {
            backend->Deleta(object);
            throw;
        }
    }

    Widget::~Widget()
    {
        if (!state_ || !state_->Valid())
            return;

        std::vector<std::shared_ptr<WidgetState>> subtree;
        state_->CollectSubtree(subtree);

        auto backend = state_->Backend();
        NativeWidget object = state_->Object();

        for (const auto &item : subtree)
            item->Invalidate();

        backend->Deleta(object);

        for (const auto &item : subtree)
            item->ReleaseResources();
    }

    bool Widget::Valid() const noexcept
    {
        return state_ && state_->Valid();
    }

    void Widget::KeepAlive(std::shared_ptr<void> resource)
    {
        if (state_ && state_->Valid())
            state_->KeepAlive(resource);
    }
}