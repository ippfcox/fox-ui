#pragma once

#include "lvgl/lvgl.h"

namespace ui
{
    class Widget;

    class LvglWidgetAccess
    {
    public:
        static lv_obj_t *NativeObject(const Widget &widget) noexcept;
    };
}