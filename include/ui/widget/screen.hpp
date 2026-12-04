#pragma once

#include "widget.hpp"

namespace ui
{
    class Screen : public Widget
    {
    public:
        explicit Screen(std::shared_ptr<WidgetBackend> backend);
        ~Screen();

        Screen(const Screen &) = delete;
        Screen &operator=(const Screen &) = delete;

        void Load();
    };
}