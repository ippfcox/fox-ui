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
        virtual void SetPosition(NativeWidget object, int32_t x, int32_t y) override;
        virtual void SetSize(NativeWidget object, int32_t width, int32_t height) override;
        virtual void SetVisible(NativeWidget object, bool visible) override;
        virtual void SetOpacity(NativeWidget object, uint8_t opacity) override;
    };
}