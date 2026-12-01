#include "lvgl_widget_backend.hpp"
#include "lvgl/lvgl.h"

namespace ui
{
    NativeWidget LvglWidgetBackend::CreateRoot()
    {
        return lv_obj_create(nullptr);
    }

    NativeWidget LvglWidgetBackend::Create(WidgetType type, NativeWidget parent)
    {
        if (!parent)
            return nullptr;

        auto lv_parent = static_cast<lv_obj_t *>(parent);

        switch (type)
        {
        case ui::WidgetType::Object:
            return lv_obj_create(lv_parent);
            break;
        }

        return nullptr;
    }

    void LvglWidgetBackend::Delete(NativeWidget object) noexcept
    {
        if (object)
            lv_obj_delete(static_cast<lv_obj_t *>(object));
    }
}