#include "ui/widget/label.hpp"
#include "widget_backend.hpp"
#include "../lvgl/font/lvgl_font_access.hpp"

namespace ui
{
    Label::Label(Widget &parent)
        : Widget(parent, WidgetType::Label)
    {
    }

    void Label::SetText(std::string_view text)
    {
        if (!Valid())
            throw std::runtime_error("Label is invalid");

        std::string new_text(text);
        SetNativeText(new_text.c_str());

        text_ = std::move(new_text);
    }

    const std::string &Label::Text() const noexcept
    {
        return text_;
    }

    void Label::SetFont(const ui::Font &font)
    {
        if (!Valid())
            throw std::runtime_error("Lable is invalid");

        if (!font.Valid())
            throw std::invalid_argument("Font is invalid");

        void *native_font = LvglFontAccess::NavtiveFont(font);
        if (!native_font)
            throw std::invalid_argument("Font is not supported by current backend");

        SetNativeFont(native_font, LvglFontAccess::LifetimeToken(font));

        font_ = font;
    }

    const ui::Font &Label::Font() const noexcept
    {
        return font_;
    }
}