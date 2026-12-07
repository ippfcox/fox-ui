#pragma once

#include "../../widget/widget_backend.hpp"

namespace ui
{
    class LvglWidgetBackend final : public WidgetBackend
    {
    public:
        NativeWidget CreateRoot() override;
        NativeWidget Create(WidgetType type, NativeWidget parent) override;
        bool SetDeleteCallback(NativeWidget object, std::function<void()> callback) override;
        void LoadScreen(NativeWidget screen) override;
        void Delete(NativeWidget object) noexcept override;

        void SetText(NativeWidget object, const char *text) override;
        void SetFont(NativeWidget object, NativeFont font) override;
    };
}