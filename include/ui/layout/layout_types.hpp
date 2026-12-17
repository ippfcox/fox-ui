#pragma once

#include <cstdint>

namespace ui
{
    struct Point
    {
        int32_t x{0};
        int32_t y{0};

        bool operator==(const Point &) const = default;
    };

    struct Size
    {
        int32_t width{0};
        int32_t height{0};

        bool operator==(const Size &) const = default;
    };

    struct Rect
    {
        Point position;
        Size size;

        bool operator==(const Rect &) const = default;
    };

    enum class SizeMode
    {
        Fixed,
        WrapContent,
        Fill,
    };

    struct SizePolicy
    {
        SizeMode horizontal{SizeMode::Fixed};
        SizeMode vertical{SizeMode::Fixed};

        bool operator==(const SizePolicy &) const = default;
    };
}