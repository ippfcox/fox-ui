#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "lvgl/lvgl.h"
#include "ui/widget/container.hpp"
#include "ui/widget/screen.hpp"
#include "ui/widget/screen_manager.hpp"
#include "widget/widget_backend.hpp"

#include "lvgl/widget/lvgl_widget_access.hpp"
#include "core/runtime_state.hpp"

namespace
{
    // Mock 后端（与 widget/test1 同语义）：
    // - Delete 递归删除整棵子树，并对子树中每个已注册回调的对象触发 delete 回调
    //   （模拟 LVGL 的 LV_EVENT_DELETE 级联）；
    // - fail_callback_ 置位时 SetDeleteCallback 返回 false（模拟回调注册失败）。
    class MockWidgetBackend : public ui::WidgetBackend
    {
    public:
        using DeleteCallback = std::function<void()>;

        ui::NativeWidget CreateRoot() override
        {
            ++create_root_count_;
            return Alloc();
        }

        ui::NativeWidget Create(ui::WidgetType type, ui::NativeWidget parent) override
        {
            ++create_count_;
            return Alloc(parent);
        }

        bool SetDeleteCallback(ui::NativeWidget object, DeleteCallback callback) override
        {
            if (fail_callback_ || !object || !callback)
                return false;

            callbacks_[object] = std::move(callback);
            ++callback_count_;
            return true;
        }

        void Delete(ui::NativeWidget object) noexcept override
        {
            ++delete_count_;
            deleted_.push_back(object);

            for (auto *item : SubtreeOf(object))
            {
                // 先触发回调（对象“刚被删除”的时刻），再从 live 集合移除
                if (auto it = callbacks_.find(item); it != callbacks_.end())
                    it->second();

                live_.erase(item);
            }
        }

        void LoadScreen(ui::NativeWidget) override {}
        void SetText(ui::NativeWidget, const char *) override {}
        void SetFont(ui::NativeWidget, ui::NativeFont) override {}
        void SetPosition(ui::NativeWidget, int32_t, int32_t) override {}
        void SetSize(ui::NativeWidget, int32_t, int32_t) override {}
        void SetVisible(ui::NativeWidget, bool) override {}
        void SetOpacity(ui::NativeWidget, uint8_t) override {}

        bool IsLive(ui::NativeWidget object) const
        {
            return live_.count(object) > 0;
        }

        int create_root_count_{0};
        int create_count_{0};
        int delete_count_{0};
        int callback_count_{0};

        bool fail_callback_{false};

        std::vector<ui::NativeWidget> deleted_;
        std::set<ui::NativeWidget> live_;

    private:
        ui::NativeWidget Alloc(ui::NativeWidget parent = nullptr)
        {
            auto *token = reinterpret_cast<ui::NativeWidget>(++seed_);
            live_.insert(token);

            if (parent)
                children_[parent].push_back(token);

            return token;
        }

        std::vector<ui::NativeWidget> SubtreeOf(ui::NativeWidget object) const
        {
            std::vector<ui::NativeWidget> out{object};
            if (auto it = children_.find(object); it != children_.end())
            {
                for (auto *child : it->second)
                {
                    auto sub = SubtreeOf(child);
                    out.insert(out.end(), sub.begin(), sub.end());
                }
            }
            return out;
        }

        std::uintptr_t seed_{0};
        std::map<ui::NativeWidget, std::vector<ui::NativeWidget>> children_;
        std::map<ui::NativeWidget, DeleteCallback> callbacks_;
    };

    // 原生对象指针（LvglWidgetAccess  friend 访问，不解引用，只做身份比较）
    ui::NativeWidget Native(const ui::Widget &widget)
    {
        return ui::LvglWidgetAccess::NativeObject(widget);
    }

    int CountIn(const std::vector<ui::NativeWidget> &v, ui::NativeWidget object)
    {
        return static_cast<int>(std::count(v.begin(), v.end(), object));
    }
}

class WidgetRuntimeTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        backend_ = std::make_shared<MockWidgetBackend>();
        runtime_ = std::make_shared<ui::RuntimeState>(); // 测试主线程构造 → 即 UI 线程
    }

    std::shared_ptr<MockWidgetBackend> backend_;
    std::shared_ptr<ui::RuntimeState> runtime_;
};

// 场景1：创建一个 Screen —— ResourceCount 增加 1
TEST_F(WidgetRuntimeTest, ScreenCreateIncrementsResourceCount)
{
    ui::Screen screen(backend_, runtime_);

    EXPECT_TRUE(screen.Valid());
    EXPECT_EQ(runtime_->ResourceCount(), 1u);
    EXPECT_EQ(backend_->live_.size(), 1u);
}

// 场景2：创建一个 Container —— ResourceCount 再增加 1
TEST_F(WidgetRuntimeTest, ContainerCreateIncrementsResourceCount)
{
    ui::Screen screen(backend_, runtime_);
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    ui::Container container(screen);

    EXPECT_TRUE(container.Valid());
    EXPECT_EQ(runtime_->ResourceCount(), 2u);
    EXPECT_EQ(backend_->live_.size(), 2u);
}

// 场景3：删除 Container —— ResourceCount 减少 1
TEST_F(WidgetRuntimeTest, DestroyContainerDecrementsResourceCount)
{
    ui::Screen screen(backend_, runtime_);
    auto container = std::make_unique<ui::Container>(screen);
    ASSERT_EQ(runtime_->ResourceCount(), 2u);

    container.reset();

    EXPECT_EQ(runtime_->ResourceCount(), 1u);
    EXPECT_TRUE(screen.Valid());
    EXPECT_EQ(backend_->live_.size(), 1u);
}

// 场景4：删除 Screen —— ResourceCount 回到 0
TEST_F(WidgetRuntimeTest, DestroyScreenReturnsResourceCountToZero)
{
    auto screen = std::make_unique<ui::Screen>(backend_, runtime_);
    {
        ui::Container container(*screen);
        ASSERT_EQ(runtime_->ResourceCount(), 2u);
    } // container 析构
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    screen.reset();

    EXPECT_EQ(runtime_->ResourceCount(), 0u);
    EXPECT_TRUE(backend_->live_.empty());
}

// 推荐场景：创建 Screen 和多个子 Widget，每一步直接检查 ResourceCount() 的变化
TEST_F(WidgetRuntimeTest, ScreenWithMultipleChildrenTracksResourceCount)
{
    ui::ScreenManager manager(backend_, runtime_);

    ui::Screen &screen = manager.Create("main");
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // Screen

    auto a = std::make_unique<ui::Container>(screen);
    EXPECT_EQ(runtime_->ResourceCount(), 2u);

    auto b = std::make_unique<ui::Container>(screen);
    EXPECT_EQ(runtime_->ResourceCount(), 3u);

    auto c = std::make_unique<ui::Container>(static_cast<ui::Widget &>(*a)); // 二级子对象
    EXPECT_EQ(runtime_->ResourceCount(), 4u);

    auto d = std::make_unique<ui::Container>(static_cast<ui::Widget &>(*b));
    EXPECT_EQ(runtime_->ResourceCount(), 5u);
    EXPECT_EQ(backend_->live_.size(), 5u); // 计数与原生对象一一对应

    d.reset();
    EXPECT_EQ(runtime_->ResourceCount(), 4u);
    c.reset();
    EXPECT_EQ(runtime_->ResourceCount(), 3u);
    b.reset();
    EXPECT_EQ(runtime_->ResourceCount(), 2u);
    a.reset();
    EXPECT_EQ(runtime_->ResourceCount(), 1u);

    EXPECT_TRUE(manager.Remove("main")); // Screen 销毁
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
    EXPECT_TRUE(backend_->live_.empty());
}

// 场景5：外部删除 native object —— 对应 token 被释放，兄弟对象不受影响
TEST_F(WidgetRuntimeTest, ExternalDeleteReleasesCorrespondingToken)
{
    ui::Screen screen(backend_, runtime_);
    ui::Container container(screen);
    ui::Container sibling(screen);
    ASSERT_EQ(runtime_->ResourceCount(), 3u);

    backend_->Delete(Native(container)); // 外部删除（模拟 LVGL 侧删除）

    EXPECT_FALSE(container.Valid());
    EXPECT_TRUE(screen.Valid());
    EXPECT_TRUE(sibling.Valid());
    EXPECT_EQ(runtime_->ResourceCount(), 2u); // 只释放了 container 的 token
}

// 场景6：删除父对象导致子对象级联删除 —— 父子 token 均被释放
TEST_F(WidgetRuntimeTest, ParentCascadeDeleteReleasesAllTokens)
{
    ui::Screen screen(backend_, runtime_);
    ui::Container a(screen);
    ui::Container b(static_cast<ui::Widget &>(a));
    ASSERT_EQ(runtime_->ResourceCount(), 3u);

    backend_->Delete(Native(screen)); // LVGL 级联删除整棵子树

    EXPECT_FALSE(screen.Valid());
    EXPECT_FALSE(a.Valid());
    EXPECT_FALSE(b.Valid());
    EXPECT_EQ(runtime_->ResourceCount(), 0u); // 父与子的 token 均已释放
    EXPECT_EQ(backend_->delete_count_, 1);    // 子树只被删除一次
    EXPECT_TRUE(backend_->live_.empty());
}

// 场景7：Widget wrapper 晚于 native object 存活 —— 不重复删除、不重复释放 token
TEST_F(WidgetRuntimeTest, WrapperOutlivingNativeObjectDoesNotDoubleRelease)
{
    auto screen = std::make_unique<ui::Screen>(backend_, runtime_);
    auto screen_obj = Native(*screen);

    auto container = std::make_unique<ui::Container>(*screen);
    auto container_obj = Native(*container);
    ASSERT_EQ(runtime_->ResourceCount(), 2u);

    backend_->Delete(container_obj); // native object 先被外部删除
    ASSERT_FALSE(container->Valid());
    ASSERT_EQ(runtime_->ResourceCount(), 1u); // token 已随回调释放

    container.reset(); // wrapper 晚于 native object 析构

    EXPECT_EQ(CountIn(backend_->deleted_, container_obj), 1); // 没有重复删除
    EXPECT_EQ(backend_->delete_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // 也没有重复释放 token

    screen.reset();
    EXPECT_EQ(CountIn(backend_->deleted_, screen_obj), 1);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 场景8：callback 注册失败 —— native object 只删除一次，token 不泄漏
TEST_F(WidgetRuntimeTest, CallbackRegistrationFailureDeletesNativeOnceAndLeaksNoToken)
{
    // 根级：Screen 创建失败
    backend_->fail_callback_ = true;
    EXPECT_THROW(ui::Screen screen(backend_, runtime_), std::runtime_error);

    EXPECT_EQ(backend_->create_root_count_, 1);
    EXPECT_EQ(backend_->delete_count_, 1); // catch 分支恰好删除一次原生对象
    EXPECT_TRUE(backend_->live_.empty());
    EXPECT_EQ(runtime_->ResourceCount(), 0u); // token 未泄漏
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Running);

    // 子级：Screen 正常，Container 的 callback 注册失败
    backend_->fail_callback_ = false;
    ui::Screen screen(backend_, runtime_);
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    backend_->fail_callback_ = true;
    EXPECT_THROW(ui::Container container(screen), std::runtime_error);
    backend_->fail_callback_ = false;

    EXPECT_EQ(backend_->create_count_, 1);
    EXPECT_EQ(backend_->delete_count_, 2); // 失败的子对象也被删除了一次
    EXPECT_EQ(backend_->live_.size(), 1u); // 只剩 Screen
    EXPECT_TRUE(screen.Valid());
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // Screen 的 token 不受影响
}

// 场景9：RuntimeState 已经 Shutdown —— 创建 Widget 失败，不泄漏 native object
TEST_F(WidgetRuntimeTest, ShutdownBlocksWidgetCreationWithoutLeakingNativeObject)
{
    runtime_->BeginShutdown();
    ASSERT_EQ(runtime_->Phase(), ui::RuntimePhase::ShuttingDown);

    // 根级：Screen 创建失败，原生对象在 catch 分支被删除
    EXPECT_THROW(ui::Screen screen(backend_, runtime_), std::logic_error);

    EXPECT_EQ(backend_->create_root_count_, 1);
    EXPECT_EQ(backend_->delete_count_, 1); // 不泄漏 native object
    EXPECT_TRUE(backend_->live_.empty());
    EXPECT_EQ(runtime_->ResourceCount(), 0u);

    // ScreenManager::Create 同样失败：CheckCanCreate 在创建原生对象之前 fail-fast，
    // 既不留下半截 Screen，也没有需要清理的原生对象
    ui::ScreenManager manager(backend_, runtime_);
    EXPECT_THROW(manager.Create("main"), std::logic_error);
    EXPECT_EQ(manager.Find("main"), nullptr);
    EXPECT_EQ(backend_->create_root_count_, 1); // 没有再调用 CreateRoot
    EXPECT_EQ(backend_->delete_count_, 1);      // 没有新的原生对象需要删除
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 场景9（子级）：Screen 已创建后进入 Shutdown —— 子 Widget 创建失败，Screen 不受影响
TEST_F(WidgetRuntimeTest, ShutdownBlocksChildCreationUnderLiveScreen)
{
    ui::Screen screen(backend_, runtime_);
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    runtime_->BeginShutdown();
    ASSERT_EQ(runtime_->Phase(), ui::RuntimePhase::ShuttingDown);

    EXPECT_THROW(ui::Container container(screen), std::logic_error);

    EXPECT_EQ(runtime_->ResourceCount(), 1u); // Screen 的 token 不受影响
    EXPECT_TRUE(screen.Valid());
    EXPECT_EQ(backend_->live_.size(), 1u);    // 失败的子对象已被删除
    EXPECT_FALSE(runtime_->TryStop());        // Screen 仍存活，不能停止

    // Stopped 之后创建同样被拒绝（用一个已停止的独立 runtime）
    auto stopped = std::make_shared<ui::RuntimeState>();
    stopped->BeginShutdown();
    ASSERT_TRUE(stopped->TryStop());
    ASSERT_EQ(stopped->Phase(), ui::RuntimePhase::Stopped);

    int deletes_before = backend_->delete_count_;
    EXPECT_THROW(ui::Screen s(backend_, stopped), std::logic_error);
    EXPECT_EQ(backend_->delete_count_, deletes_before + 1); // 不泄漏 native object
    EXPECT_EQ(stopped->ResourceCount(), 0u);
}
