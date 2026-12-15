#include "ui/widget/screen_manager.hpp"
#include "../core/runtime_state.hpp"

namespace ui
{
    ScreenManager::ScreenManager(std::shared_ptr<WidgetBackend> backend,
        std::shared_ptr<RuntimeState> runtime)
        : backend_(std::move(backend)), runtime_(std::move(runtime))
    {
        if (!backend_ || !runtime_)
            throw std::invalid_argument("ScreenManager requires a valid backend and runtime");
    }

    ScreenManager::~ScreenManager()
    {
        Clear();
    }

    Screen &ScreenManager::Create(const std::string &name)
    {
        if (name.empty())
            throw std::invalid_argument("Screen name cannot be empty");

        if (screens_.contains(name))
            throw std::invalid_argument("Screen name already exists");

        runtime_->CheckCanCreate();

        auto screen = std::make_unique<Screen>(backend_, runtime_);
        auto *result = screen.get();

        screens_.emplace(name, std::move(screen));

        return *result;
    }

    Screen *ScreenManager::Find(const std::string &name) noexcept
    {
        if (!screens_.contains(name))
            return nullptr;

        return screens_.at(name).get();
    }

    const Screen *ScreenManager::Find(const std::string &name) const noexcept
    {
        if (!screens_.contains(name))
            return nullptr;

        return screens_.at(name).get();
    }

    bool ScreenManager::Load(const std::string &name)
    {
        auto *screen = Find(name);
        if (!screen || !screen->Valid())
            return false;

        screen->Load();
        active_ = screen;

        return true;
    }

    bool ScreenManager::Remove(const std::string &name)
    {
        if (!screens_.contains(name))
            return false;

        Screen *screen = screens_.at(name).get();

        if (active_ == screen)
        {
            if (screen->Valid())
                return false;

            active_ = nullptr;
        }

        screens_.erase(name);

        return true;
    }

    void ScreenManager::Clear() noexcept
    {
        active_ = nullptr;
        screens_.clear();
    }

    Screen *ScreenManager::Active() noexcept
    {
        if (active_ && !active_->Valid())
            active_ = nullptr;

        return active_;
    }

    const Screen *ScreenManager::Active() const noexcept
    {
        if (active_ && !active_->Valid())
            return nullptr;

        return active_;
    }

}