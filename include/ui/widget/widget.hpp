#pragma once

#include <memory>

namespace ui
{
    class WidgetState;
    class WidgetBackend;
    class LvglWidgetAccess;
    class RuntimeState;

    enum class WidgetType;

    class Widget
    {
    public:
        virtual ~Widget();

        Widget(const Widget &) = delete;
        Widget &operator=(const Widget &) = delete;

        Widget(Widget &&) = delete;
        Widget &operator=(Widget &&) = delete;

        bool Valid() const noexcept;
        void LoadAsScreen();

        void SetNativeText(const char *text);
        void SetNativeFont(void *font, std::shared_ptr<void> lifetime);

    protected:
        Widget(std::shared_ptr<WidgetBackend> backend,
            std::shared_ptr<RuntimeState> runtime);
        explicit Widget(Widget &parent);
        Widget(Widget &parent, WidgetType type);
        // void KeepAlive(std::shared_ptr<void> resource);

    private:
        std::shared_ptr<WidgetState> state_;

        friend class LvglWidgetAccess;
    };

}