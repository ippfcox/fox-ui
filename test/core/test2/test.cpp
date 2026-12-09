#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include "core/runtime_resource.hpp"
#include "core/runtime_state.hpp"

class RuntimeResourceTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // 测试主线程构造 → 令牌只能在主线程上创建/释放
        state_ = std::make_shared<ui::RuntimeState>();
    }

    std::shared_ptr<ui::RuntimeState> state_;
};

// 补充项：令牌不可拷贝，可移动且移动不抛
TEST(RuntimeResourceTraitTest, NonCopyableAndNothrowMovable)
{
    static_assert(!std::is_copy_constructible_v<ui::RuntimeResource>);
    static_assert(!std::is_copy_assignable_v<ui::RuntimeResource>);
    static_assert(std::is_nothrow_move_constructible_v<ui::RuntimeResource>);
    static_assert(std::is_nothrow_move_assignable_v<ui::RuntimeResource>);
    static_assert(std::is_default_constructible_v<ui::RuntimeResource>);
    static_assert(std::is_nothrow_destructible_v<ui::RuntimeResource>);
}

// 补充项：默认构造的令牌不持有任何东西，也不计数
TEST_F(RuntimeResourceTest, DefaultConstructedTokenHoldsNothing)
{
    ui::RuntimeResource token;

    EXPECT_FALSE(token.Valid());
    EXPECT_EQ(state_->ResourceCount(), 0u);

    EXPECT_NO_THROW(token.Reset());
    EXPECT_FALSE(token.Valid());
    EXPECT_EQ(state_->ResourceCount(), 0u);
}

// 测试项2：创建资源令牌 —— 计数变为 1；作用域结束自动释放
TEST_F(RuntimeResourceTest, CreateTokenIncrementsResourceCount)
{
    {
        ui::RuntimeResource token(state_);

        EXPECT_TRUE(token.Valid());
        EXPECT_EQ(state_->ResourceCount(), 1u);
    }

    EXPECT_EQ(state_->ResourceCount(), 0u);
}

// 测试项3：释放令牌 —— 计数恢复为 0，且 Reset 幂等
TEST_F(RuntimeResourceTest, ReleaseTokenRestoresCount)
{
    ui::RuntimeResource token(state_);
    ASSERT_EQ(state_->ResourceCount(), 1u);

    token.Reset();

    EXPECT_FALSE(token.Valid());
    EXPECT_EQ(state_->ResourceCount(), 0u);

    token.Reset(); // 二次释放：不会把计数减成负数
    EXPECT_EQ(state_->ResourceCount(), 0u);
}

// 测试项4：移动令牌 —— 计数不变，源令牌失效不再释放
TEST_F(RuntimeResourceTest, MoveConstructKeepsResourceCount)
{
    ui::RuntimeResource source(state_);
    ASSERT_EQ(state_->ResourceCount(), 1u);

    ui::RuntimeResource moved(std::move(source));

    EXPECT_EQ(state_->ResourceCount(), 1u); // 所有权转移，不重复计数
    EXPECT_TRUE(moved.Valid());
    EXPECT_FALSE(source.Valid());

    {
        ui::RuntimeResource inner(std::move(moved));
        EXPECT_EQ(state_->ResourceCount(), 1u);
    } // 只有最终持有者释放一次

    EXPECT_EQ(state_->ResourceCount(), 0u);
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Running);
}

// 测试项5：移动赋值 —— 原令牌被释放，计数正确
TEST_F(RuntimeResourceTest, MoveAssignmentReleasesOriginalToken)
{
    ui::RuntimeResource lhs(state_);
    ui::RuntimeResource rhs(state_);
    ASSERT_EQ(state_->ResourceCount(), 2u);

    lhs = std::move(rhs); // lhs 原令牌释放，rhs 的所有权转入 lhs

    EXPECT_EQ(state_->ResourceCount(), 1u);
    EXPECT_TRUE(lhs.Valid());
    EXPECT_FALSE(rhs.Valid());

    // 自移动赋值：不应释放掉自己持有的资源
    lhs = std::move(lhs);
    EXPECT_EQ(state_->ResourceCount(), 1u);
    EXPECT_TRUE(lhs.Valid());

    // 赋值给空令牌：只是接管，不改变计数
    ui::RuntimeResource empty;
    empty = std::move(lhs);
    EXPECT_EQ(state_->ResourceCount(), 1u);
    EXPECT_FALSE(lhs.Valid());
    EXPECT_TRUE(empty.Valid());
}

// 补充项：RuntimeState 为空 —— 抛出 invalid_argument
TEST_F(RuntimeResourceTest, NullRuntimeThrows)
{
    std::shared_ptr<ui::RuntimeState> null_runtime;

    EXPECT_THROW(ui::RuntimeResource token(null_runtime), std::invalid_argument);
    EXPECT_THROW(ui::RuntimeResource token(nullptr), std::invalid_argument);
}

// 测试项8：Shutdown 后销毁令牌 —— 允许（含移动后的令牌）
TEST_F(RuntimeResourceTest, DestroyingTokenDuringShutdownIsAllowed)
{
    ui::RuntimeResource token(state_);
    ui::RuntimeResource moved(std::move(token));
    ASSERT_EQ(state_->ResourceCount(), 1u);

    state_->BeginShutdown();
    ASSERT_EQ(state_->Phase(), ui::RuntimePhase::ShuttingDown);

    EXPECT_NO_THROW(moved.Reset());
    EXPECT_EQ(state_->ResourceCount(), 0u);

    // 归零后才能真正停止
    EXPECT_TRUE(state_->TryStop());
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Stopped);
}

// 补充项：Shutdown 之前持有的令牌若仍存活，TryStop 不会成功
TEST_F(RuntimeResourceTest, UndrainedTokenBlocksStop)
{
    ui::RuntimeResource token(state_);
    state_->BeginShutdown();

    EXPECT_FALSE(state_->TryStop());

    token = ui::RuntimeResource(); // 用空令牌移动赋值来释放原来的令牌
    EXPECT_EQ(state_->ResourceCount(), 0u);

    EXPECT_TRUE(state_->TryStop());
    EXPECT_EQ(state_->Phase(), ui::RuntimePhase::Stopped);
}

// 补充项：令牌自身持有 RuntimeState —— Runtime 由令牌与外部共同保活
TEST_F(RuntimeResourceTest, TokenKeepsRuntimeStateAlive)
{
    std::weak_ptr<ui::RuntimeState> weak_state = state_;
    ui::RuntimeResource token(state_);

    state_.reset(); // 外部引用释放，只剩令牌

    EXPECT_FALSE(weak_state.expired());
    EXPECT_EQ(weak_state.lock()->ResourceCount(), 1u);

    token.Reset(); // 令牌释放后 RuntimeState 才被销毁

    EXPECT_TRUE(weak_state.expired());
}
