#pragma once

#include <functional>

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
    };
}