#pragma once

#include <unordered_map>
#include "screen.hpp"

namespace ui
{
    class WidgetBackend;

    class ScreenManager
    {
    public:
        ScreenManager(std::shared_ptr<WidgetBackend> backend,
            std::shared_ptr<RuntimeState> runtime);
        ~ScreenManager();

        ScreenManager(const ScreenManager &) = delete;
        ScreenManager &operator=(const ScreenManager &) = delete;
        ScreenManager(ScreenManager &&) = delete;
        ScreenManager &operator=(ScreenManager &&) = delete;

        Screen &Create(const std::string &name);

        Screen *Find(const std::string &name) noexcept;
        const Screen *Find(const std::string &name) const noexcept;

        bool Load(const std::string &name);

        bool Remove(const std::string &name);
        void Clear() noexcept;

        Screen *Active() noexcept;
        const Screen *Active() const noexcept;

    private:
        std::shared_ptr<WidgetBackend> backend_;
        std::shared_ptr<RuntimeState> runtime_;

        std::unordered_map<std::string, std::unique_ptr<Screen>> screens_;
        Screen *active_{nullptr};
    };
}