#pragma once

#include <functional>

namespace ui
{
    using NativeWidget = void *;

    enum class WidgetType
    {
        Object,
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
    };
}