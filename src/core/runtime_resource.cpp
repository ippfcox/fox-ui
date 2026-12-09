#include "runtime_resource.hpp"
#include "runtime_state.hpp"

namespace ui
{
    RuntimeResource::RuntimeResource(std::shared_ptr<RuntimeState> runtime)
        : runtime_(std::move(runtime))
    {
        if (!runtime_)
            throw std::invalid_argument("RuntimeState is null");

        runtime_->AcquireResource();
    }

    RuntimeResource::~RuntimeResource()
    {
        Reset();
    }

    RuntimeResource::RuntimeResource(RuntimeResource &&other) noexcept
        : runtime_(std::move(other.runtime_))
    {
    }

    RuntimeResource &RuntimeResource::operator=(RuntimeResource &&other) noexcept
    {
        if (this != &other)
        {
            Reset();
            runtime_ = std::move(other.runtime_);
        }

        return *this;
    }

    bool RuntimeResource::Valid() const noexcept
    {
        return static_cast<bool>(runtime_);
    }

    void RuntimeResource::Reset() noexcept
    {
        if (runtime_)
        {
            runtime_->ReleaseResource();
            runtime_.reset();
        }
    }
}