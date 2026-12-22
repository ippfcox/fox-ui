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
            throw std::runtime_error("Failed to register widget delete callback");
    }
}

namespace ui
{
    Widget::Widget(std::shared_ptr<WidgetBackend> backend, std::shared_ptr<RuntimeState> runtime)
    {
        if (!backend)
            throw std::invalid_argument("Widget backend is null");

        NativeWidget object = backend->CreateRoot();
        if (!object)
            throw std::runtime_error("Failed to create root widget");

        try
        {
            state_ = std::make_shared<WidgetState>(backend, object, std::move(runtime));

            RegisterDeleteCallback(state_);

            state_->SetOwner(this);
        }
        catch (...)
        {
            backend->Delete(object);

            if (state_)
                state_->Invalidate();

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

        auto runtime = parent.state_->Runtime();

        NativeWidget object = backend->Create(type, parent.state_->Object());
        if (!object)
            throw std::runtime_error("Failed to create native widget");

        try
        {
            state_ = std::make_shared<WidgetState>(backend, object, std::move(runtime));

            RegisterDeleteCallback(state_);

            state_->SetOwner(this);
            state_->SetParent(parent.state_);
            parent.state_->AddChild(state_);
        }
        catch (...)
        {
            backend->Delete(object);

            if (state_)
                state_->Invalidate();

            throw;
        }
    }

    Widget::~Widget()
    {
        if (!state_)
            return;

        state_->SetOwner(nullptr);

        if (state_->Valid())
        {
            auto backend = state_->Backend();
            NativeWidget object = state_->Object();

            backend->Delete(object);
        }

        state_->Invalidate();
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

    void Widget::SetPosition(int32_t x, int32_t y)
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        state_->Backend()->SetPosition(state_->Object(), x, y);
    }

    void Widget::SetSize(int32_t width, int32_t height)
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        state_->LayoutState().requested_size = {.width = width, .height = height};

        state_->Backend()->SetSize(state_->Object(), width, height);
    }

    void Widget::SetVisible(bool visible)
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        state_->Backend()->SetVisible(state_->Object(), visible);
    }

    void Widget::SetOpacity(uint8_t opacity)
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        state_->Backend()->SetOpacity(state_->Object(), opacity);
    }

    void Widget::SetSizePolicy(struct SizePolicy policy)
    {
        if (!state_ || !state_->Valid())
            throw std::runtime_error("Widget is invalid");

        state_->LayoutState().size_policy = policy;
    }

    struct SizePolicy Widget::SizePolicy() const noexcept
    {
        if (!state_)
            return {};

        return state_->LayoutState().size_policy;
    }

    Size Widget::RequestedSize() const noexcept
    {
        if (!state_)
            return {};

        return state_->LayoutState().requested_size;
    }

    Size Widget::Measure(Size available) const
    {
        return MeasureContent(available);
    }

    Size Widget::MeasureContent(Size available) const
    {
        return {};
    }

    // void Widget::KeepAlive(std::shared_ptr<void> resource)
    // {
    //     if (state_ && state_->Valid())
    //         state_->KeepAlive(resource);
    // }
}