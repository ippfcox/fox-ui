#pragma once

#include <memory>

namespace ui
{
    class RuntimeState;
    class FontManager;
    class ScreenManager;
    class WidgetBackend;
    class FontBackend;

    class UIContext
    {
    public:
        UIContext(std::shared_ptr<WidgetBackend> widget_backend, std::shared_ptr<FontBackend> font_backend);
        ~UIContext();

        UIContext(const UIContext &) = delete;
        UIContext &operator=(const UIContext &) = delete;

        UIContext(const UIContext &&) = delete;
        UIContext &operator=(const UIContext &&) = delete;

        FontManager &Fonts() noexcept;
        const FontManager &Fonts() const noexcept;

        ScreenManager &Screens() noexcept;
        const ScreenManager &Screens() const noexcept;

        bool Shutdown();

    private:
        std::shared_ptr<RuntimeState> runtime_state_;

        std::shared_ptr<WidgetBackend> widget_backend_;
        std::shared_ptr<FontBackend> font_backend_;

        std::unique_ptr<FontManager> font_manager_;
        std::unique_ptr<ScreenManager> screen_manager_;
    };
}