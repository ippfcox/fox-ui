#pragma once

#include <thread>
#include <utility>

namespace ui
{
    enum class RuntimePhase
    {
        Running,
        ShuttingDown,
        Stopped,
    };

    class RuntimeState
    {
    public:
        RuntimeState();

        RuntimeState(const RuntimeState &) = delete;
        RuntimeState &operator=(const RuntimeState &) = delete;

        RuntimePhase Phase() const noexcept;
        std::size_t ResourceCount() const noexcept;

        bool IsUIThread() const noexcept;

        void CheckUIThread() const;
        void CheckCanCreate() const;
        void CheckCanDestroy() const;

        void BeginShutdown();
        bool TryStop();

    private:
        friend class RuntimeResource;

        void AcquireResource();
        void ReleaseResource() noexcept;

        std::thread::id ui_thread_;
        RuntimePhase phase_{RuntimePhase::Running};
        std::size_t resource_count_{0};
    };
}