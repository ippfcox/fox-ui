#pragma once

#include <functional>
#include <cstdint>

namespace ui
{
    using NativeWidget = void *;
    using NativeFont = void *;

    enum class WidgetType
    {
        Object,
        Label,
    };

    class WidgetBackend
    {
    public:
        virtual ~WidgetBackend() = default;

        virtual NativeWidget CreateRoot() = 0;
        virtual NativeWidget Create(WidgetType type, NativeWidget parent) = 0;
        virtual bool SetDeleteCallback(NativeWidget object, std::function<void()> callback) = 0;
        virtual void LoadScreen(NativeWidget screen) = 0;
        virtual void Delete(NativeWidget object) noexcept = 0;

        virtual void SetText(NativeWidget object, const char *text) = 0;
        virtual void SetFont(NativeWidget object, NativeFont font) = 0;
        virtual void SetPosition(NativeWidget object, int32_t x, int32_t y) = 0;
        virtual void SetSize(NativeWidget object, int32_t width, int32_t height) = 0;
        virtual void SetVisible(NativeWidget object, bool visible) = 0;
        virtual void SetOpacity(NativeWidget object, uint8_t opacity) = 0;
    };
}