#include "ui/widget/container.hpp"
#include "widget_backend.hpp"

namespace ui
{
    Container::Container(Widget &parent)
        : Widget(parent, WidgetType::Object)
    {
    }
}