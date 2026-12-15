#include "ui/context/ui_context.hpp"
#include "ui/font/font_manager.hpp"
#include "ui/widget/screen_manager.hpp"
#include "../core/runtime_state.hpp"

namespace ui
{
    UIContext::UIContext(std::shared_ptr<WidgetBackend> widget_backend, std::shared_ptr<FontBackend> font_backend)
        : widget_backend_(widget_backend), font_backend_(font_backend)
    {
        if (!widget_backend_ || !font_backend_)
            throw std::invalid_argument("UIContext requires valid backends");

        runtime_state_ = std::make_shared<RuntimeState>();

        font_manager_ = std::make_unique<FontManager>(font_backend_, runtime_state_);
        screen_manager_ = std::make_unique<ScreenManager>(widget_backend_, runtime_state_);
    }

    UIContext::~UIContext()
    {
        Shutdown();
    }

    FontManager &UIContext::Fonts() noexcept
    {
        return *font_manager_;
    }

    const FontManager &UIContext::Fonts() const noexcept
    {
        return *font_manager_;
    }

    ScreenManager &UIContext::Screens() noexcept
    {
        return *screen_manager_;
    }

    const ScreenManager &UIContext::Screens() const noexcept
    {
        return *screen_manager_;
    }

    bool UIContext::Shutdown()
    {
        runtime_state_->BeginShutdown();

        screen_manager_->Clear();
        font_manager_->Shutdown();

        return runtime_state_->TryStop();
    }
}