#pragma once

#include <vector>
#include <memory>
#include "widget_backend.hpp"
#include "../core/runtime_resource.hpp"

namespace ui
{
    class RuntimeState;

    class WidgetState
    {
    public:
        WidgetState(std::shared_ptr<WidgetBackend> backend, NativeWidget object,
            std::shared_ptr<RuntimeState> runtime)
            : backend_(std::move(backend)), runtime_(std::move(runtime)),
              runtime_resource_(runtime_), object_(object)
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

        const std::shared_ptr<RuntimeState> &Runtime() const noexcept
        {
            return runtime_;
        }

        void Invalidate() noexcept
        {
            object_ = nullptr;
            resources_.clear();
            runtime_resource_.Reset();
        }

        void KeepAlive(const std::string &key, std::shared_ptr<void> resource)
        {
            if (resource)
                resources_.insert_or_assign(key, std::move(resource));
            else
                resources_.erase(key);
        }

    private:
        std::shared_ptr<WidgetBackend> backend_;
        std::shared_ptr<RuntimeState> runtime_;
        RuntimeResource runtime_resource_;

        NativeWidget object_{nullptr};
        std::unordered_map<std::string, std::shared_ptr<void>> resources_;
    };
}