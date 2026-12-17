#pragma once

#include "lvgl/lvgl.h"

namespace ui
{
    class Widget;
    class WidgetState;

    class LvglWidgetAccess
    {
    public:
        static lv_obj_t *NativeObject(const Widget &widget) noexcept;
        static WidgetState &State(Widget &widget);
        static const WidgetState &State(const Widget &widget);
    };
}