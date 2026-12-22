#pragma once

#include <memory>
#include <cstdint>
#include "ui/layout/layout_types.hpp"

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
        void SetPosition(int32_t x, int32_t y);
        void SetSize(int32_t width, int32_t height);
        void SetVisible(bool visible);
        void SetOpacity(uint8_t opacity);

        void SetSizePolicy(struct SizePolicy policy);
        struct SizePolicy SizePolicy() const noexcept;
        Size RequestedSize() const noexcept;

        Size Measure(Size available) const;

    protected:
        Widget(std::shared_ptr<WidgetBackend> backend,
            std::shared_ptr<RuntimeState> runtime);
        explicit Widget(Widget &parent);
        Widget(Widget &parent, WidgetType type);
        virtual Size MeasureContent(Size available) const;

    private:
        std::shared_ptr<WidgetState> state_;

        friend class LvglWidgetAccess;
    };

}