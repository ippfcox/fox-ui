#pragma once

#include <memory>

namespace ui
{
    class RuntimeState;

    class RuntimeResource
    {
    public:
        RuntimeResource() = default;
        explicit RuntimeResource(std::shared_ptr<RuntimeState> runtime);

        ~RuntimeResource();

        RuntimeResource(const RuntimeResource &) = delete;
        RuntimeResource &operator=(const RuntimeResource &) = delete;

        RuntimeResource(RuntimeResource &&other) noexcept;
        RuntimeResource &operator=(RuntimeResource &&other) noexcept;

        bool Valid() const noexcept;

        void Reset() noexcept;

    private:
        std::shared_ptr<RuntimeState> runtime_;
    };
}