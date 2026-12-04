#include "ui/widget/screen.hpp"

namespace ui
{
    Screen::Screen(std::shared_ptr<WidgetBackend> backend)
        : Widget(std::move(backend))
    {
    }

    void Screen::Load()
    {
        LoadAsScreen();
    }
}