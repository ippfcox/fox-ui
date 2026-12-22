#pragma once

namespace ui
{
    class LayoutParams
    {
    public:
        virtual ~LayoutParams() = default;

        LayoutParams() = default;
        LayoutParams(const LayoutParams &) = default;
        LayoutParams &operator=(const LayoutParams &) = default;
    };
}