#pragma once

#include "layout_types.hpp"

namespace ui
{
    class Container;

    class Layout
    {
    public:
        virtual ~Layout() = default;

        Layout(const Layout &) = delete;
        Layout &operator=(const Layout &) = delete;

        Layout(Layout &&) = delete;
        Layout &operator=(Layout &&) = delete;

        virtual Size Measure(const Container &container, Size available) const = 0;
        virtual void Arrange(Container &container, Rect bounds) const = 0;

    protected:
        Layout() = default;
    };
}