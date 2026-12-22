#pragma once

#include <vector>
#include <memory>
#include "ui/widget/widget.hpp"
#include "ui/layout/layout_types.hpp"
#include "widget_backend.hpp"
#include "../core/runtime_resource.hpp"

namespace ui
{
    class RuntimeState;

    struct WidgetLayoutState
    {
        SizePolicy size_policy{};
        Size requested_size{};
    };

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

        Widget *Owner() const noexcept
        {
            return owner_;
        }

        void SetOwner(Widget *owner) noexcept
        {
            owner_ = owner;
        }

        WidgetLayoutState &LayoutState() noexcept
        {
            return layout_;
        }

        const WidgetLayoutState &LayoutState() const noexcept
        {
            return layout_;
        }

        const std::shared_ptr<WidgetBackend> &Backend() const noexcept
        {
            return backend_;
        }

        const std::shared_ptr<RuntimeState> &Runtime() const noexcept
        {
            return runtime_;
        }

        void SetParent(const std::shared_ptr<WidgetState> &parent) noexcept
        {
            parent_ = parent;
        }

        std::shared_ptr<WidgetState> Parent() const noexcept
        {
            return parent_.lock();
        }

        void AddChild(const std::shared_ptr<WidgetState> &child)
        {
            if (!child)
                return;

            children_.emplace_back(child);
        }

        void RemoveChild(const WidgetState *child) noexcept
        {
            std::erase_if(children_, [child](const auto &weak_child) {
                auto locked = weak_child.lock();
                return !locked || locked.get() == child;
            });
        }

        std::vector<std::shared_ptr<WidgetState>> Children() const
        {
            std::vector<std::shared_ptr<WidgetState>> result;
            result.reserve(children_.size());

            for (const auto &weak_child : children_)
            {
                if (auto child = weak_child.lock())
                    result.emplace_back(std::move(child));
            }

            return result;
        }

        void Invalidate() noexcept
        {
            if (!Valid())
                return;

            object_ = nullptr;
            owner_ = nullptr;

            resources_.clear();
            runtime_resource_.Reset();

            DetachFromParent();
            DetachChildren();
        }

        void KeepAlive(const std::string &key, std::shared_ptr<void> resource)
        {
            if (resource)
                resources_.insert_or_assign(key, std::move(resource));
            else
                resources_.erase(key);
        }

    private:
        void DetachFromParent() noexcept
        {
            if (auto parent = parent_.lock())
                parent->RemoveChild(this);

            parent_.reset();
        }

        void DetachChildren() noexcept
        {
            for (const auto &weak_child : children_)
            {
                if (auto child = weak_child.lock())
                {
                    auto parent = child->parent_.lock();
                    if (parent.get() == this)
                        child->parent_.reset();
                }
            }

            children_.clear();
        }

        std::shared_ptr<WidgetBackend> backend_;
        std::shared_ptr<RuntimeState> runtime_;
        RuntimeResource runtime_resource_;

        NativeWidget object_{nullptr};
        Widget *owner_{nullptr};
        WidgetLayoutState layout_;

        std::weak_ptr<WidgetState> parent_;
        std::vector<std::weak_ptr<WidgetState>> children_;

        std::unordered_map<std::string, std::shared_ptr<void>> resources_;
    };
}