#include <memory>
#include "lvgl_widget_backend.hpp"
#include "lvgl/lvgl.h"

namespace ui
{
    using DeleteCallback = std::function<void()>;

    void OnObjectDelete(lv_event_t *event)
    {
        auto *callback = static_cast<DeleteCallback *>(lv_event_get_user_data(event));
        if (!callback)
            return;

        std::unique_ptr<DeleteCallback> holder(callback);
        if (*holder)
            (*holder)();
    }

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
        case ui::WidgetType::Label:
            return lv_label_create(lv_parent);
            break;
        }

        return nullptr;
    }

    bool LvglWidgetBackend::SetDeleteCallback(NativeWidget object, std::function<void()> callback)
    {
        if (!object || !callback)
            return false;

        auto holder = std::unique_ptr<DeleteCallback>(new (std::nothrow) DeleteCallback(std::move(callback)));
        if (!holder)
            return false;

        auto *descriptor = lv_obj_add_event_cb(static_cast<lv_obj_t *>(object), OnObjectDelete, LV_EVENT_DELETE, holder.get());
        if (!descriptor)
            return false;

        auto p = holder.release();

        return true;
    }

    void LvglWidgetBackend::LoadScreen(NativeWidget screen)
    {
        if (!screen)
            return;

        lv_screen_load(static_cast<lv_obj_t *>(screen));
    }

    void LvglWidgetBackend::Delete(NativeWidget object) noexcept
    {
        if (object)
            lv_obj_delete(static_cast<lv_obj_t *>(object));
    }

    void LvglWidgetBackend::SetText(NativeWidget object, const char *text)
    {
        if (!object || !text)
            return;

        lv_label_set_text(static_cast<lv_obj_t *>(object), text);
    }

    void LvglWidgetBackend::SetFont(NativeWidget object, NativeFont font)
    {
        if (!object || !font)
            return;

        lv_obj_set_style_text_font(static_cast<lv_obj_t *>(object), static_cast<lv_font_t *>(font), LV_PART_MAIN);
    }

    void LvglWidgetBackend::SetPosition(NativeWidget object, int32_t x, int32_t y)
    {
        if (!object)
            return;

        lv_obj_set_pos(static_cast<lv_obj_t *>(object), static_cast<lv_coord_t>(x), static_cast<lv_coord_t>(y));
    }

    void LvglWidgetBackend::SetSize(NativeWidget object, int32_t width, int32_t height)
    {
        if (!object)
            return;

        lv_obj_set_size(static_cast<lv_obj_t *>(object), static_cast<lv_coord_t>(width), static_cast<lv_coord_t>(height));
    }

    void LvglWidgetBackend::SetVisible(NativeWidget object, bool visible)
    {
        if (!object)
            return;

        lv_obj_set_hidden(static_cast<lv_obj_t *>(object), !visible);
    }

    void LvglWidgetBackend::SetOpacity(NativeWidget object, uint8_t opacity)
    {
        if (!object)
            return;

        lv_obj_set_style_opa(static_cast<lv_obj_t *>(object), static_cast<lv_opa_t>(opacity), LV_PART_MAIN);
    }

}