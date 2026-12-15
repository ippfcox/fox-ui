#pragma once

#include "widget.hpp"

namespace ui
{
    class RuntimeState;

    class Screen : public Widget
    {
    public:
        Screen(std::shared_ptr<WidgetBackend> backend,
            std::shared_ptr<RuntimeState> runtime);
        ~Screen() = default;

        Screen(const Screen &) = delete;
        Screen &operator=(const Screen &) = delete;

        void Load();
    };
}