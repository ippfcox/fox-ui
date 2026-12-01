#pragma once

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
        virtual void Deleta(NativeWidget object) noexcept = 0;
    };
}