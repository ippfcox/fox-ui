#pragma once

#include <vector>
#include <memory>
#include "widget_backend.hpp"

namespace ui
{
    class WidgetState : public std::enable_shared_from_this<WidgetState>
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

        void AddChild(const std::shared_ptr<WidgetState> &child)
        {
            children_.emplace_back(child);
        }

        void KeepAlive(std::shared_ptr<void> resource)
        {
            if (resource)
                resources_.emplace_back(std::move(resource));
        }

        void CollectSubtree(std::vector<std::shared_ptr<WidgetState>> &result)
        {
            result.emplace_back(shared_from_this());

            for (const auto &weak_child : children_)
            {
                if (auto child = weak_child.lock())
                    child->CollectSubtree(result);
            }
        }

        void Invalidate() noexcept
        {
            object_ = nullptr;
            children_.clear();
        }

        void ReleaseResources() noexcept
        {
            resources_.clear();
        }

    private:
        std::shared_ptr<WidgetBackend> backend_;
        NativeWidget object_{nullptr};

        std::vector<std::weak_ptr<WidgetState>> children_;
        std::vector<std::shared_ptr<void>> resources_;
    };
}