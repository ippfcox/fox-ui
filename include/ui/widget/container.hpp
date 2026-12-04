#pragma once

#include "widget.hpp"

namespace ui
{
    class Container : public Widget
    {
    public:
        explicit Container(Widget &parent);
        ~Container() override = default;

        Container(const Container &) = delete;
        Container &operator=(const Container &) = delete;
    };
}