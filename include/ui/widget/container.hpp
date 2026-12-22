#pragma once

#include "widget.hpp"
#include "ui/layout/layout.hpp"

namespace ui
{
    class Container : public Widget
    {
    public:
        explicit Container(Widget &parent);
        ~Container() override = default;

        Container(const Container &) = delete;
        Container &operator=(const Container &) = delete;

        void SetLayout(std::unique_ptr<class Layout> layout);
        class Layout *Layout() noexcept;
        const class Layout *Layout() const noexcept;

    private:
        std::unique_ptr<class Layout> layout_;
    };
}