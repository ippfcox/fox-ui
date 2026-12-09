#include "runtime_state.hpp"

namespace ui
{
    RuntimeState::RuntimeState()
        : ui_thread_(std::this_thread::get_id())
    {
    }

    RuntimePhase RuntimeState::Phase() const noexcept
    {
        return phase_;
    }

    std::size_t RuntimeState::ResourceCount() const noexcept
    {
        return resource_count_;
    }

    bool RuntimeState::IsUIThread() const noexcept
    {
        return std::this_thread::get_id() == ui_thread_;
    }

    void RuntimeState::CheckUIThread() const
    {
        if (!IsUIThread())
            throw std::logic_error("Operation must run on UI thread");
    }

    void RuntimeState::CheckCanCreate() const
    {
        CheckUIThread();

        if (phase_ != RuntimePhase::Running)
            throw std::logic_error("UI Runtime is not running");
    }

    void RuntimeState::CheckCanDestroy() const
    {
        CheckUIThread();

        if (phase_ == RuntimePhase::Stopped)
            throw std::logic_error("UI Runtime has stopped");
    }

    void RuntimeState::BeginShutdown()
    {
        CheckUIThread();

        if (phase_ == RuntimePhase::Stopped)
            return;

        phase_ = RuntimePhase::ShuttingDown;
    }

    bool RuntimeState::TryStop()
    {
        CheckUIThread();

        if (phase_ == RuntimePhase::Stopped)
            return true;

        if (phase_ != RuntimePhase::ShuttingDown || resource_count_ != 0)
            return false;

        phase_ = RuntimePhase::Stopped;

        return true;
    }

    void RuntimeState::AcquireResource()
    {
        CheckCanCreate();
        ++resource_count_;
    }

    void RuntimeState::ReleaseResource() noexcept
    {
        if (!IsUIThread() || resource_count_ == 0)
            std::terminate();

        --resource_count_;
    }

}