#include "ui/widget/widget.hpp"
#include "lvgl/lvgl.h"

#include "widget_backend.hpp"
#include "widget_state.hpp"

namespace
{
    void RegisterDeleteCallback(const std::shared_ptr<ui::WidgetState> &state)
    {
        std::weak_ptr<ui::WidgetState> weak_state = state;

        const bool success = state->Backend()->SetDeleteCallback(state->Object(), [weak_state] {
            if (auto locked = weak_state.lock())
                locked->Invalidate();
        });

        if (!success)
        {
            auto backend = state->Backend();
            auto object = state->Object();

            state->Invalidate();
            backend->Delete(object);

            throw std::runtime_error("Failed to register widget delete callback");
        }
    }
}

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
            RegisterDeleteCallback(state_);
        }
        catch (...)
        {
            backend->Delete(object);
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
            RegisterDeleteCallback(state_);
        }
        catch (...)
        {
            backend->Delete(object);
            throw;
        }
    }

    Widget::~Widget()
    {
        if (!state_ || !state_->Valid())
            return;

        auto backend = state_->Backend();
        NativeWidget object = state_->Object();

        state_->Invalidate();
        backend->Delete(object);
    }

    bool Widget::Valid() const noexcept
    {
        return state_ && state_->Valid();
    }

    void Widget::LoadAsScreen()
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        state_->Backend()->LoadScreen(state_->Object());
    }

    void Widget::SetNativeText(const char *text)
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        state_->Backend()->SetText(state_->Object(), text);
    }

    void Widget::SetNativeFont(NativeFont font, std::shared_ptr<void> lifetime)
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        if (!font || !lifetime)
            throw std::runtime_error("Invalid font");

        state_->KeepAlive("font", std::move(lifetime));

        state_->Backend()->SetFont(state_->Object(), font);
    }

    // void Widget::KeepAlive(std::shared_ptr<void> resource)
    // {
    //     if (state_ && state_->Valid())
    //         state_->KeepAlive(resource);
    // }
}