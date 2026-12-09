#include <gtest/gtest.h>

#include <exception>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

#include "core/runtime_resource.hpp"
#include "core/runtime_state.hpp"

namespace
{
    // 在另一个线程执行 fn：返回它抛出的异常（没抛出则返回 nullptr）。
    // 断言统一回到 UI 线程（测试主线程）做，避免断言跨线程。
    template <typename Fn>
    std::exception_ptr RunOffUiThread(Fn &&fn)
    {
        std::exception_ptr error;

        std::thread worker([&] {
            try
            {
                fn();
            }
            catch (...)
            {
                error = std::current_exception();
            }
        });

        worker.join();

        return error;
    }

    // 断言 fn 在非 UI 线程执行时抛出 std::logic_error
    template <typename Fn>
    void ExpectLogicErrorOffUiThread(Fn &&fn)
    {
        auto error = RunOffUiThread(std::forward<Fn>(fn));

        ASSERT_NE(error, nullptr) << "非 UI 线程执行应当抛出异常";

        try
        {
            std::rethrow_exception(error);
        }
        catch (const std::logic_error &)
        {
            // 预期
        }
        catch (const std::exception &e)
        {
            FAIL() << "期望 std::logic_error，实际: " << e.what();
        }
    }
}

class RuntimeStateTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // 在测试主线程构造 → 该线程即 UI 线程
        state_ = std::make_shared<ui::RuntimeState>();
    }

    std::shared_ptr<ui::RuntimeState> state_;
};

// 补充项：RuntimeState 不可拷贝、不可移动
TEST(RuntimeStateTraitTest, NonCopyableAndNonMovable)
{
    static_assert(!std::is_copy_constructible_v<ui::RuntimeState>);
    static_assert(!std::is_copy_assignable_v<ui::RuntimeState>);
    static_assert(!std::is_move_constructible_v<ui::RuntimeState>);
    static_assert(!std::is_move_assignable_v<ui::RuntimeState>);
    static_assert(std::is_default_constructible_v<ui::RuntimeState>);
}

// 测试项1：初始状态 —— Running，资源计数为 0，构造线程即 UI 线程
TEST_F(RuntimeStateTest, InitialStateIsRunningWithZeroResources)
{
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Running);
    EXPECT_EQ(state_->ResourceCount(), 0u);
    EXPECT_TRUE(state_->IsUIThread());

    // UI 线程上的受检查操作全部通过
    EXPECT_NO_THROW(state_->CheckUIThread());
    EXPECT_NO_THROW(state_->CheckCanCreate());
    EXPECT_NO_THROW(state_->CheckCanDestroy());
}

// 测试项6：BeginShutdown —— 状态变为 ShuttingDown
TEST_F(RuntimeStateTest, BeginShutdownEntersShuttingDown)
{
    state_->BeginShutdown();

    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::ShuttingDown);
    EXPECT_EQ(state_->ResourceCount(), 0u);

    // 重复 BeginShutdown 是幂等的
    state_->BeginShutdown();
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::ShuttingDown);
}

// 测试项7：Shutdown 后创建资源 —— 抛出异常，且不增加计数
TEST_F(RuntimeStateTest, CreatingResourceAfterShutdownThrows)
{
    state_->BeginShutdown();
    ASSERT_EQ(state_->Phase(), ui::RuntimePhase::ShuttingDown);

    EXPECT_THROW(ui::RuntimeResource token(state_), std::logic_error);
    EXPECT_EQ(state_->ResourceCount(), 0u);

    EXPECT_THROW(state_->CheckCanCreate(), std::logic_error);
    EXPECT_EQ(state_->ResourceCount(), 0u);

    // 销毁侧仍然允许
    EXPECT_NO_THROW(state_->CheckCanDestroy());
}

// 测试项8：Shutdown 后销毁资源 —— 允许
TEST_F(RuntimeStateTest, DestroyingResourceAfterShutdownIsAllowed)
{
    ui::RuntimeResource token(state_);
    ASSERT_EQ(state_->ResourceCount(), 1u);

    state_->BeginShutdown();
    ASSERT_EQ(state_->Phase(), ui::RuntimePhase::ShuttingDown);

    EXPECT_NO_THROW(state_->CheckCanDestroy());
    EXPECT_NO_THROW(token.Reset());
    EXPECT_EQ(state_->ResourceCount(), 0u);
}

// 测试项9：有资源时 TryStop —— 返回 false，状态不变
TEST_F(RuntimeStateTest, TryStopFailsWhileResourcesAreAlive)
{
    ui::RuntimeResource outer(state_);
    ASSERT_EQ(state_->ResourceCount(), 1u);

    // 还没 BeginShutdown，也不能直接停
    EXPECT_FALSE(state_->TryStop());
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Running);

    state_->BeginShutdown();
    ASSERT_EQ(state_->Phase(), ui::RuntimePhase::ShuttingDown);

    EXPECT_FALSE(state_->TryStop()); // 仍有资源存活
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::ShuttingDown);
}

// 测试项10：资源归零后 TryStop —— 返回 true，状态变为 Stopped
TEST_F(RuntimeStateTest, TryStopSucceedsOnceResourcesDrained)
{
    {
        ui::RuntimeResource outer(state_);
        ASSERT_EQ(state_->ResourceCount(), 1u);

        state_->BeginShutdown();
        EXPECT_FALSE(state_->TryStop());
    } // 令牌析构 → 计数归零

    ASSERT_EQ(state_->ResourceCount(), 0u);
    EXPECT_TRUE(state_->TryStop());
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Stopped);

    // 已 Stopped：TryStop 幂等返回 true，BeginShutdown 不会回退状态
    EXPECT_TRUE(state_->TryStop());
    state_->BeginShutdown();
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Stopped);
}

// 测试项11：Stopped 后创建资源 —— 抛出异常
TEST_F(RuntimeStateTest, CreatingResourceAfterStoppedThrows)
{
    state_->BeginShutdown();
    ASSERT_TRUE(state_->TryStop());
    ASSERT_EQ(state_->Phase(), ui::RuntimePhase::Stopped);

    EXPECT_THROW(ui::RuntimeResource token(state_), std::logic_error);
    EXPECT_EQ(state_->ResourceCount(), 0u);

    EXPECT_THROW(state_->CheckCanCreate(), std::logic_error);
}

// 补充项：Stopped 后 CheckCanDestroy 抛异常（ShuttingDown 不抛）
TEST_F(RuntimeStateTest, CheckCanDestroyThrowsAfterStopped)
{
    state_->BeginShutdown();
    EXPECT_NO_THROW(state_->CheckCanDestroy());

    ASSERT_TRUE(state_->TryStop());
    EXPECT_THROW(state_->CheckCanDestroy(), std::logic_error);
}

// 测试项12：非 UI 线程执行受检查操作 —— 抛出 logic_error，且不改变状态
TEST_F(RuntimeStateTest, CheckedOperationsThrowOnNonUiThread)
{
    ASSERT_TRUE(state_->IsUIThread());

    bool ui_flag_on_worker = true;
    auto no_error = RunOffUiThread([&] { ui_flag_on_worker = state_->IsUIThread(); });
    EXPECT_EQ(no_error, nullptr); // IsUIThread 本身只是查询，不抛异常
    EXPECT_FALSE(ui_flag_on_worker);

    ExpectLogicErrorOffUiThread([&] { state_->CheckUIThread(); });
    ExpectLogicErrorOffUiThread([&] { state_->CheckCanCreate(); });
    ExpectLogicErrorOffUiThread([&] { state_->CheckCanDestroy(); });
    ExpectLogicErrorOffUiThread([&] { state_->BeginShutdown(); });
    ExpectLogicErrorOffUiThread([&] { state_->TryStop(); });

    // 跨线程调用全部被拒绝，状态没有任何变化
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Running);
    EXPECT_EQ(state_->ResourceCount(), 0u);
    EXPECT_TRUE(state_->IsUIThread());
}

// 补充项：非 UI 线程创建令牌 —— 抛异常且不留下计数（构造失败即无析构）
TEST_F(RuntimeStateTest, CreatingTokenOnNonUiThreadThrows)
{
    ExpectLogicErrorOffUiThread([&] {
        ui::RuntimeResource token(state_);
        (void)token;
    });

    EXPECT_EQ(state_->ResourceCount(), 0u);
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Running);

    // UI 线程上仍可正常创建/释放
    ui::RuntimeResource token(state_);
    EXPECT_TRUE(token.Valid());
    EXPECT_EQ(state_->ResourceCount(), 1u);
}

// 补充项：多令牌计数累加与逐个释放
TEST_F(RuntimeStateTest, ResourceCountTracksEveryToken)
{
    ui::RuntimeResource a(state_);
    EXPECT_EQ(state_->ResourceCount(), 1u);

    ui::RuntimeResource b(state_);
    EXPECT_EQ(state_->ResourceCount(), 2u);

    {
        ui::RuntimeResource c(state_);
        EXPECT_EQ(state_->ResourceCount(), 3u);
    }
    EXPECT_EQ(state_->ResourceCount(), 2u);

    b.Reset();
    EXPECT_EQ(state_->ResourceCount(), 1u);

    state_->BeginShutdown();
    EXPECT_FALSE(state_->TryStop());

    a.Reset();
    EXPECT_EQ(state_->ResourceCount(), 0u);
    EXPECT_TRUE(state_->TryStop());
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Stopped);
}
