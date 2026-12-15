#include "ui/widget/screen.hpp"

namespace ui
{
    Screen::Screen(std::shared_ptr<WidgetBackend> backend,
        std::shared_ptr<RuntimeState> runtime)
        : Widget(std::move(backend), std::move(runtime))
    {
    }

    void Screen::Load()
    {
        LoadAsScreen();
    }
}