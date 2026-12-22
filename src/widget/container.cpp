#include "ui/widget/container.hpp"
#include "widget_backend.hpp"

namespace ui
{
    Container::Container(Widget &parent)
        : Widget(parent, WidgetType::Object)
    {
    }

    void Container::SetLayout(std::unique_ptr<class Layout> layout)
    {
        layout_ = std::move(layout);
    }

    class Layout *Container::Layout() noexcept
    {
        return layout_.get();
    }

    const class Layout *Container::Layout() const noexcept
    {
        return layout_.get();
    }

}