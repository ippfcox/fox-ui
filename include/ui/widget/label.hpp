#pragma once

#include "widget.hpp"
#include "../font/font.hpp"

namespace ui
{
    class Label : public Widget
    {
        explicit Label(Widget &parent);
        ~Label() override = default;

        Label(const Label &) = delete;
        Label &operator=(const Label &) = delete;

        void SetText(std::string_view text);
        const std::string &Text() const noexcept;

        void SetFont(const Font &font);
        const Font &Font() const noexcept;

    private:
        std::string text_;
        class Font font_;
    };
}