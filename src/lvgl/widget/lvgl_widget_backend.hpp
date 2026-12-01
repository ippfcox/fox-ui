#pragma once

#include "../../widget/widget_backend.hpp"

namespace ui
{
    class LvglWidgetBackend final : public WidgetBackend
    {
    public:
        NativeWidget CreateRoot() override;
        NativeWidget Create(WidgetType type, NativeWidget parent) override;
        void Deleta(NativeWidget object) noexcept override;
    };
}