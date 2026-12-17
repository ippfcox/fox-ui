#include "lvgl_widget_access.hpp"
#include "ui/widget/widget.hpp"
#include "../../widget/widget_state.hpp"

namespace ui
{
    lv_obj_t *LvglWidgetAccess::NativeObject(const Widget &widget) noexcept
    {
        if (!widget.state_ || !widget.state_->Valid())
            return nullptr;

        return static_cast<lv_obj_t *>(widget.state_->Object());
    }

    WidgetState &LvglWidgetAccess::State(Widget &widget)
    {
        if (!widget.state_)
            throw std::runtime_error("Widget state is unavailable");

        return *widget.state_;
    }

    const WidgetState &LvglWidgetAccess::State(const Widget &widget)
    {
        if (!widget.state_)
            throw std::runtime_error("Widget state is unavailable");

        return *widget.state_;
    }
}