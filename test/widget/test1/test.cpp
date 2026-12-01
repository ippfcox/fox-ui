#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ui/widget/widget.hpp"
#include "widget/widget_backend.hpp"

namespace
{
    // 用递增整数当作假的 NativeWidget（void*），从不解引用，只做身份比较。
    // live_ 记录“已创建且未被 Delete”的对象，用于断言没有失控/泄漏的原生对象。
    class MockWidgetBackend : public ui::WidgetBackend
    {
    public:
        ui::NativeWidget CreateRoot() override
        {
            ++create_root_count_;
            return fail_root_ ? nullptr : Alloc();
        }

        ui::NativeWidget Create(ui::WidgetType type, ui::NativeWidget parent) override
        {
            ++create_count_;
            parents_.push_back(parent);
            return fail_create_ ? nullptr : Alloc();
        }

        void Delete(ui::NativeWidget object) noexcept override
        {
            ++delete_count_;
            deleted_.push_back(object);
            log_.push_back("delete");
            live_.erase(object);
        }

        bool IsLive(ui::NativeWidget object) const
        {
            return live_.count(object) > 0;
        }

        int create_root_count_{0};
        int create_count_{0};
        int delete_count_{0};

        bool fail_root_{false};   // 让 CreateRoot 返回 nullptr
        bool fail_create_{false}; // 让 Create 返回 nullptr

        ui::NativeWidget last_created_{nullptr};
        std::vector<ui::NativeWidget> parents_; // Create 收到的 parent 参数序列
        std::vector<ui::NativeWidget> deleted_; // Delete 收到的对象序列
        std::vector<std::string> log_;          // 事件顺序：delete / release
        std::set<ui::NativeWidget> live_;

    private:
        ui::NativeWidget Alloc()
        {
            auto *token = reinterpret_cast<ui::NativeWidget>(++seed_);
            live_.insert(token);
            last_created_ = token;
            return token;
        }

        std::uintptr_t seed_{0};
    };

    // 附属资源：析构时向共享 log_ 记一笔，用于验证释放时机
    class ResourceTracker
    {
    public:
        explicit ResourceTracker(std::vector<std::string> &log) : log_(log)
        {
            log_.push_back("acquire");
        }

        ~ResourceTracker()
        {
            log_.push_back("release");
        }

    private:
        std::vector<std::string> &log_;
    };

    // Widget 构造函数是 protected 且禁拷贝/禁移动，测试通过派生类构造
    class TestWidget : public ui::Widget
    {
    public:
        explicit TestWidget(std::shared_ptr<ui::WidgetBackend> backend)
            : Widget(std::move(backend))
        {
        }

        explicit TestWidget(ui::Widget &parent)
            : Widget(parent)
        {
        }

        TestWidget(ui::Widget &parent, ui::WidgetType type)
            : Widget(parent, type)
        {
        }

        using ui::Widget::KeepAlive; // protected 成员，测试中放开以便挂载附属资源
    };
}

class WidgetTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        backend_ = std::make_shared<MockWidgetBackend>();
    }

    std::shared_ptr<MockWidgetBackend> backend_;
};

// 测试项1：创建根 Widget，CreateRoot 恰好调用一次
TEST_F(WidgetTest, CreateRootWidgetCallsCreateRootOnce)
{
    TestWidget root(backend_);

    EXPECT_TRUE(root.Valid());
    EXPECT_EQ(backend_->create_root_count_, 1);
    EXPECT_EQ(backend_->create_count_, 0);
    EXPECT_EQ(backend_->live_.size(), 1u);
}

// 测试项2：创建子 Widget，Create 收到的 parent 就是父对象的原生对象
TEST_F(WidgetTest, ChildUsesParentAsNativeParent)
{
    TestWidget root(backend_);
    auto root_obj = backend_->last_created_;

    TestWidget child(static_cast<ui::Widget &>(root));

    ASSERT_EQ(backend_->parents_.size(), 1u);
    EXPECT_EQ(backend_->parents_[0], root_obj);
    EXPECT_TRUE(child.Valid());
    EXPECT_EQ(backend_->live_.size(), 2u);
}

// 测试项3：创建无效父对象的子 Widget，构造抛 invalid_argument
TEST_F(WidgetTest, ChildOfInvalidParentThrows)
{
    auto root = std::make_unique<TestWidget>(backend_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));

    root.reset(); // 销毁父对象 → 子 Widget 被置为无效

    ASSERT_FALSE(child->Valid());
    EXPECT_THROW(TestWidget grandchild(static_cast<ui::Widget &>(*child)), std::invalid_argument);
    EXPECT_EQ(backend_->create_count_, 1); // 没有产生新的原生对象
}

// 测试项4：销毁子 Widget，只删除子对象，父对象不受影响
TEST_F(WidgetTest, DestroyChildDeletesOnlyChild)
{
    TestWidget root(backend_);
    auto root_obj = backend_->last_created_;

    ui::NativeWidget child_obj = nullptr;
    {
        TestWidget child(static_cast<ui::Widget &>(root));
        child_obj = backend_->last_created_;
    }

    EXPECT_EQ(backend_->delete_count_, 1);
    ASSERT_EQ(backend_->deleted_.size(), 1u);
    EXPECT_EQ(backend_->deleted_[0], child_obj);
    EXPECT_TRUE(root.Valid());
    EXPECT_TRUE(backend_->IsLive(root_obj));
    EXPECT_FALSE(backend_->IsLive(child_obj));
}

// 测试项5：销毁父 Widget，整棵子树只调用一次 Delete（LVGL 递归删除子对象）
TEST_F(WidgetTest, DestroyParentDeletesSubtreeWithSingleDelete)
{
    auto root = std::make_unique<TestWidget>(backend_);
    auto root_obj = backend_->last_created_;
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto child_obj = backend_->last_created_;
    auto grandchild = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*child));
    auto grandchild_obj = backend_->last_created_;

    root.reset();

    EXPECT_EQ(backend_->delete_count_, 1);
    ASSERT_EQ(backend_->deleted_.size(), 1u);
    EXPECT_EQ(backend_->deleted_[0], root_obj);
    // 子/孙对象没有被单独删除
    EXPECT_TRUE(backend_->IsLive(child_obj));
    EXPECT_TRUE(backend_->IsLive(grandchild_obj));
}

// 测试项6：父对象销毁后，子 Widget（C++ 对象仍在）Valid() 为 false
TEST_F(WidgetTest, ChildInvalidAfterParentDestroyed)
{
    auto root = std::make_unique<TestWidget>(backend_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto grandchild = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*child));

    root.reset();

    EXPECT_FALSE(child->Valid());
    EXPECT_FALSE(grandchild->Valid());
}

// 测试项7：父对象销毁后再销毁子 Widget，不会重复删除 LVGL 对象
TEST_F(WidgetTest, DestroyChildAfterParentDoesNotDoubleDelete)
{
    auto root = std::make_unique<TestWidget>(backend_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto grandchild = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*child));

    root.reset();
    ASSERT_EQ(backend_->delete_count_, 1);

    child.reset();
    grandchild.reset();

    EXPECT_EQ(backend_->delete_count_, 1); // 没有第二次 Delete
}

// 测试项8：销毁 Widget 时，先删除 Native Object，再释放 KeepAlive 的附属资源
TEST_F(WidgetTest, DestroyDeletesNativeBeforeReleasingResources)
{
    TestWidget root(backend_);

    {
        TestWidget child(static_cast<ui::Widget &>(root));
        auto resource = std::make_shared<ResourceTracker>(backend_->log_);
        child.KeepAlive(resource);
        resource.reset(); // 只剩 WidgetState 持有
    }

    ASSERT_EQ(backend_->log_.size(), 3u);
    EXPECT_EQ(backend_->log_[0], "acquire");
    EXPECT_EQ(backend_->log_[1], "delete");  // 先删原生对象
    EXPECT_EQ(backend_->log_[2], "release"); // 后释放附属资源
}

// 测试项9：Backend 创建失败时抛异常，且不留下未管理的原生对象
TEST_F(WidgetTest, BackendCreateFailureLeavesNothingUnmanaged)
{
    // 根创建失败：CreateRoot 返回 nullptr
    backend_->fail_root_ = true;
    EXPECT_THROW(TestWidget bad_root(backend_), std::runtime_error);
    EXPECT_EQ(backend_->create_root_count_, 1);
    EXPECT_EQ(backend_->delete_count_, 0);
    EXPECT_TRUE(backend_->live_.empty());

    // 子创建失败：Create 返回 nullptr
    backend_->fail_root_ = false;
    TestWidget root(backend_);
    backend_->fail_create_ = true;
    EXPECT_THROW(TestWidget bad_child(static_cast<ui::Widget &>(root)), std::runtime_error);
    EXPECT_EQ(backend_->delete_count_, 0);
    EXPECT_EQ(backend_->live_.size(), 1u); // 只剩 root，没有失控对象
    EXPECT_TRUE(root.Valid());
}
