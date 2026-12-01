#pragma once

#include <vector>
#include <memory>
#include "widget_backend.hpp"

namespace ui
{
    class WidgetState
    {
    public:
        WidgetState(std::shared_ptr<WidgetBackend> backend, NativeWidget object)
            : backend_(std::move(backend)), object_(object)
        {
        }

        WidgetState(const WidgetState &) = delete;
        WidgetState &operator=(const WidgetState &) = delete;

        bool Valid() const noexcept
        {
            return object_ != nullptr;
        }

        NativeWidget Object() const noexcept
        {
            return object_;
        }

        const std::shared_ptr<WidgetBackend> &Backend() const noexcept
        {
            return backend_;
        }

        void Invalidate() noexcept
        {
            object_ = nullptr;
        }

        void KeepAlive(std::shared_ptr<void> resource)
        {
            if (resource)
                resources_.emplace_back(std::move(resource));
        }

    private:
        std::shared_ptr<WidgetBackend> backend_;
        NativeWidget object_{nullptr};

        std::vector<std::shared_ptr<void>> resources_;
    };
}