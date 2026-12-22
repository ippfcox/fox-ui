#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "lvgl/lvgl.h"
#include "ui/font/font_manager.hpp"
#include "ui/layout/layout.hpp"
#include "ui/widget/container.hpp"
#include "ui/widget/label.hpp"
#include "ui/widget/screen.hpp"
#include "ui/widget/screen_manager.hpp"
#include "ui/widget/widget.hpp"
#include "widget/widget_backend.hpp"
#include "widget/widget_state.hpp"

#include "lvgl/widget/lvgl_widget_access.hpp"
#include "lvgl/widget/lvgl_widget_backend.hpp"

#include "core/runtime_state.hpp"

namespace
{
    struct Position
    {
        int32_t x;
        int32_t y;
    };

    struct Size
    {
        int32_t width;
        int32_t height;
    };

    // 用递增整数当作假的 NativeWidget（void*），从不解引用，只做身份比较。
    // 模拟新后端语义：Delete 递归删除整棵子树，并对子树中每个已注册回调的对象
    // 触发 delete 回调（对应 LVGL 的 LV_EVENT_DELETE 级联）。
    class MockWidgetBackend : public ui::WidgetBackend
    {
    public:
        using DeleteCallback = std::function<void()>;

        ui::NativeWidget CreateRoot() override
        {
            ++create_root_count_;
            return fail_root_ ? nullptr : Alloc();
        }

        ui::NativeWidget Create(ui::WidgetType type, ui::NativeWidget parent) override
        {
            ++create_count_;
            parents_.push_back(parent);
            return fail_create_ ? nullptr : Alloc(parent);
        }

        bool SetDeleteCallback(ui::NativeWidget object, DeleteCallback callback) override
        {
            if (!object || !callback)
                return false;

            callbacks_[object] = std::move(callback);
            ++callback_count_;
            return true;
        }

        void Delete(ui::NativeWidget object) noexcept override
        {
            ++delete_count_;
            deleted_.push_back(object);
            log_.push_back("delete");

            for (auto *item : SubtreeOf(object))
            {
                // 先触发回调（对象“刚被删除”的时刻），再从 live 集合移除
                if (auto it = callbacks_.find(item); it != callbacks_.end())
                    it->second();

                live_.erase(item);
            }
        }

        void LoadScreen(ui::NativeWidget screen) override
        {
            ++load_count_;
            loaded_.push_back(screen);
        }

        void SetText(ui::NativeWidget object, const char *text) override
        {
            ++set_text_count_;
            texts_[object] = text ? text : "";
        }

        void SetFont(ui::NativeWidget object, ui::NativeFont font) override
        {
            ++set_font_count_;
            fonts_[object] = font;
        }

        void SetPosition(ui::NativeWidget object, int32_t x, int32_t y) override
        {
            ++set_position_count_;
            positions_[object] = Position{x, y};
        }

        void SetSize(ui::NativeWidget object, int32_t width, int32_t height) override
        {
            ++set_size_count_;
            sizes_[object] = Size{width, height};
        }

        void SetVisible(ui::NativeWidget object, bool visible) override
        {
            ++set_visible_count_;
            visibility_[object] = visible;
        }

        void SetOpacity(ui::NativeWidget object, uint8_t opacity) override
        {
            ++set_opacity_count_;
            opacity_[object] = opacity;
        }

        bool IsLive(ui::NativeWidget object) const
        {
            return live_.count(object) > 0;
        }

        int create_root_count_{0};
        int create_count_{0};
        int delete_count_{0};
        int callback_count_{0};
        int load_count_{0};
        int set_text_count_{0};
        int set_font_count_{0};
        int set_position_count_{0};
        int set_size_count_{0};
        int set_visible_count_{0};
        int set_opacity_count_{0};

        bool fail_root_{false};
        bool fail_create_{false};

        std::map<ui::NativeWidget, std::string> texts_;
        std::map<ui::NativeWidget, ui::NativeFont> fonts_;
        std::map<ui::NativeWidget, Position> positions_;
        std::map<ui::NativeWidget, Size> sizes_;
        std::map<ui::NativeWidget, bool> visibility_;
        std::map<ui::NativeWidget, uint8_t> opacity_;

        ui::NativeWidget last_created_{nullptr};
        std::vector<ui::NativeWidget> parents_;
        std::vector<ui::NativeWidget> deleted_;
        std::vector<std::string> log_;
        std::vector<ui::NativeWidget> loaded_;
        std::set<ui::NativeWidget> live_;

    private:
        ui::NativeWidget Alloc(ui::NativeWidget parent = nullptr)
        {
            auto *token = reinterpret_cast<ui::NativeWidget>(++seed_);
            live_.insert(token);
            last_created_ = token;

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

    // 持有一份 Font 并记录“Font 被释放”的时刻，用于验证 FontResource 不早于原生对象删除
    class FontHolderTracker
    {
    public:
        FontHolderTracker(std::shared_ptr<ui::Font> font, std::vector<std::string> &log)
            : font_(std::move(font)), log_(log)
        {
            log_.push_back("hold_font");
        }

        ~FontHolderTracker()
        {
            log_.push_back("release_font");
        }

    private:
        std::shared_ptr<ui::Font> font_;
        std::vector<std::string> &log_;
    };

    // 真实 LVGL 后端 + 调用计数（组合委托，LvglWidgetBackend 是 final 不可继承）
    class CountingLvglBackend : public ui::WidgetBackend
    {
    public:
        ui::NativeWidget CreateRoot() override
        {
            ++create_root_count_;
            return inner_.CreateRoot();
        }

        ui::NativeWidget Create(ui::WidgetType type, ui::NativeWidget parent) override
        {
            ++create_count_;
            return inner_.Create(type, parent);
        }

        bool SetDeleteCallback(ui::NativeWidget object, std::function<void()> callback) override
        {
            ++callback_count_;
            return inner_.SetDeleteCallback(object, std::move(callback));
        }

        void Delete(ui::NativeWidget object) noexcept override
        {
            ++delete_count_;
            inner_.Delete(object);
        }

        void LoadScreen(ui::NativeWidget screen) override
        {
            ++load_count_;
            inner_.LoadScreen(screen);
        }

        void SetText(ui::NativeWidget object, const char *text) override
        {
            ++set_text_count_;
            inner_.SetText(object, text);
        }

        void SetFont(ui::NativeWidget object, ui::NativeFont font) override
        {
            ++set_font_count_;
            inner_.SetFont(object, font);
        }

        void SetPosition(ui::NativeWidget object, int32_t x, int32_t y) override
        {
            ++set_position_count_;
            inner_.SetPosition(object, x, y);
        }

        void SetSize(ui::NativeWidget object, int32_t width, int32_t height) override
        {
            ++set_size_count_;
            inner_.SetSize(object, width, height);
        }

        void SetVisible(ui::NativeWidget object, bool visible) override
        {
            ++set_visible_count_;
            inner_.SetVisible(object, visible);
        }

        void SetOpacity(ui::NativeWidget object, uint8_t opacity) override
        {
            ++set_opacity_count_;
            inner_.SetOpacity(object, opacity);
        }

        int create_root_count_{0};
        int create_count_{0};
        int delete_count_{0};
        int callback_count_{0};
        int load_count_{0};
        int set_text_count_{0};
        int set_font_count_{0};
        int set_position_count_{0};
        int set_size_count_{0};
        int set_visible_count_{0};
        int set_opacity_count_{0};

    private:
        ui::LvglWidgetBackend inner_;
    };

    // Widget 构造函数是 protected 且禁拷贝/禁移动，测试通过派生类构造
    class TestWidget : public ui::Widget
    {
    public:
        TestWidget(std::shared_ptr<ui::WidgetBackend> backend,
            std::shared_ptr<ui::RuntimeState> runtime)
            : Widget(std::move(backend), std::move(runtime))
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
    };

    // 尺寸模型项7：覆盖 MeasureContent 验证虚函数分发与参数透传
    class MeasuredWidget : public ui::Widget
    {
    public:
        MeasuredWidget(std::shared_ptr<ui::WidgetBackend> backend,
            std::shared_ptr<ui::RuntimeState> runtime)
            : Widget(std::move(backend), std::move(runtime))
        {
        }

        explicit MeasuredWidget(ui::Widget &parent)
            : Widget(parent)
        {
        }

    protected:
        ui::Size MeasureContent(ui::Size available) const override
        {
            // 返回可用尺寸的一半：同时验证分发到了子类、且 available 原样传入
            return ui::Size{available.width / 2, available.height / 2};
        }
    };

    // 假的原生字体指针：Mock 后端不解引用，只用来携带生命周期令牌
    ui::NativeFont FakeNativeFont()
    {
        return reinterpret_cast<ui::NativeFont>(static_cast<std::uintptr_t>(0xF0BC));
    }

    ui::NativeWidget Native(ui::Widget &widget)
    {
        return ui::LvglWidgetAccess::NativeObject(widget);
    }

    // ---- font 测试辅助（同 font/test1） ----
    class MockFontResource : public ui::FontResource
    {
    public:
        explicit MockFontResource(int &live_count) : live_count_(live_count) { ++live_count_; }
        ~MockFontResource() override { --live_count_; }

    private:
        int &live_count_;
    };

    class MockFontBackend : public ui::FontBackend
    {
    public:
        std::unique_ptr<ui::FontResource> Create(const std::string &path,
            const ui::FontDescriptor &descriptor) override
        {
            ++create_count_;
            return std::make_unique<MockFontResource>(live_count_);
        }

        int create_count_{0};
        int live_count_{0};
    };

    bool g_lvgl_inited = false;

    // Container Layout 测试辅助：用析构计数验证 Layout 生命周期
    class TestLayout : public ui::Layout
    {
    public:
        explicit TestLayout(int &destroy_count) : destroy_count_(destroy_count) {}
        ~TestLayout() override { ++destroy_count_; }

        ui::Size Measure(const ui::Container &, ui::Size available) const override
        {
            return available;
        }

        void Arrange(ui::Container &, ui::Rect) const override {}

    private:
        int &destroy_count_;
    };
}

// =====================================================================
// 第一组：原有 9 项（Mock 后端），已按新设计适配：
// 子级联失效现在由 delete 回调触发，Mock 的 Delete 模拟 LVGL 级联语义
// =====================================================================
class WidgetTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        backend_ = std::make_shared<MockWidgetBackend>();
        runtime_ = std::make_shared<ui::RuntimeState>(); // Widget 需要 RuntimeState
    }

    std::shared_ptr<ui::RuntimeState> runtime_;
    std::shared_ptr<MockWidgetBackend> backend_;
};

// 测试项1：创建根 Widget，CreateRoot 恰好调用一次
TEST_F(WidgetTest, CreateRootWidgetCallsCreateRootOnce)
{
    TestWidget root(backend_, runtime_);

    EXPECT_TRUE(root.Valid());
    EXPECT_EQ(backend_->create_root_count_, 1);
    EXPECT_EQ(backend_->create_count_, 0);
    EXPECT_EQ(backend_->live_.size(), 1u);
}

// 测试项2：创建子 Widget，Create 收到的 parent 就是父对象的原生对象
TEST_F(WidgetTest, ChildUsesParentAsNativeParent)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    TestWidget child(static_cast<ui::Widget &>(root));

    ASSERT_EQ(backend_->parents_.size(), 1u);
    EXPECT_EQ(backend_->parents_[0], root_obj);
    EXPECT_TRUE(child.Valid());
    EXPECT_EQ(backend_->live_.size(), 2u);
    // 根和子对象各自注册一次删除回调
    EXPECT_EQ(backend_->callback_count_, 2);
}

// 测试项3：创建无效父对象的子 Widget，构造抛 invalid_argument
TEST_F(WidgetTest, ChildOfInvalidParentThrows)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));

    root.reset(); // 销毁父对象 → 级联 delete 回调把子 Widget 置无效

    ASSERT_FALSE(child->Valid());
    EXPECT_THROW(TestWidget grandchild(static_cast<ui::Widget &>(*child)), std::invalid_argument);
    EXPECT_EQ(backend_->create_count_, 1);
}

// 测试项4：销毁子 Widget，只删除子对象，父对象不受影响
TEST_F(WidgetTest, DestroyChildDeletesOnlyChild)
{
    TestWidget root(backend_, runtime_);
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

// 测试项5：销毁父 Widget，只调用一次 Delete；子级联失效由 delete 回调完成
TEST_F(WidgetTest, DestroyParentDeletesSubtreeWithSingleDelete)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto root_obj = backend_->last_created_;
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto child_obj = backend_->last_created_;
    auto grandchild = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*child));
    auto grandchild_obj = backend_->last_created_;

    root.reset();

    EXPECT_EQ(backend_->delete_count_, 1);
    ASSERT_EQ(backend_->deleted_.size(), 1u);
    EXPECT_EQ(backend_->deleted_[0], root_obj);
    // 子/孙对象随子树级联销毁，没有被单独 Delete
    EXPECT_FALSE(backend_->IsLive(child_obj));
    EXPECT_FALSE(backend_->IsLive(grandchild_obj));
    EXPECT_FALSE(child->Valid());
    EXPECT_FALSE(grandchild->Valid());
}

// 测试项6：父对象销毁后，子 Widget（C++ 对象仍在）Valid() 为 false
TEST_F(WidgetTest, ChildInvalidAfterParentDestroyed)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto grandchild = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*child));

    root.reset();

    EXPECT_FALSE(child->Valid());
    EXPECT_FALSE(grandchild->Valid());
}

// 测试项7：父对象销毁后再销毁子 Widget，不会重复删除原生对象
TEST_F(WidgetTest, DestroyChildAfterParentDoesNotDoubleDelete)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto grandchild = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*child));

    root.reset();
    ASSERT_EQ(backend_->delete_count_, 1);

    child.reset();
    grandchild.reset();

    EXPECT_EQ(backend_->delete_count_, 1);
}

// 测试项8：销毁 Widget 时，先删除原生对象，再释放 KeepAlive 的附属资源
TEST_F(WidgetTest, DestroyDeletesNativeBeforeReleasingResources)
{
    TestWidget root(backend_, runtime_);

    {
        TestWidget child(static_cast<ui::Widget &>(root));
        auto resource = std::make_shared<ResourceTracker>(backend_->log_);
        child.SetNativeFont(FakeNativeFont(), std::static_pointer_cast<void>(resource));
        resource.reset();
    }

    ASSERT_EQ(backend_->log_.size(), 3u);
    EXPECT_EQ(backend_->log_[0], "acquire");
    EXPECT_EQ(backend_->log_[1], "delete");
    EXPECT_EQ(backend_->log_[2], "release");
}

// 测试项9：Backend 创建失败时抛异常，且不留下未管理的原生对象
TEST_F(WidgetTest, BackendCreateFailureLeavesNothingUnmanaged)
{
    backend_->fail_root_ = true;
    EXPECT_THROW(TestWidget bad_root(backend_, runtime_), std::runtime_error);
    EXPECT_EQ(backend_->create_root_count_, 1);
    EXPECT_EQ(backend_->delete_count_, 0);
    EXPECT_TRUE(backend_->live_.empty());

    backend_->fail_root_ = false;
    TestWidget root(backend_, runtime_);
    backend_->fail_create_ = true;
    EXPECT_THROW(TestWidget bad_child(static_cast<ui::Widget &>(root)), std::runtime_error);
    EXPECT_EQ(backend_->delete_count_, 0);
    EXPECT_EQ(backend_->live_.size(), 1u);
    EXPECT_TRUE(root.Valid());
}

// =====================================================================
// 第二组：新增项，使用真实 LVGL 后端（外部 lv_obj_delete / 事件级联）
// =====================================================================
class LvglWidgetTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        if (!g_lvgl_inited)
        {
            lv_init();
            lv_display_create(480, 320); // 无 flush 的假显示，仅对象操作
            g_lvgl_inited = true;
        }
    }

    void SetUp() override
    {
        backend_ = std::make_shared<CountingLvglBackend>();
        runtime_ = std::make_shared<ui::RuntimeState>(); // Widget 需要 RuntimeState
    }

    std::shared_ptr<ui::RuntimeState> runtime_;
    std::shared_ptr<CountingLvglBackend> backend_;
};

// 新增项1：主动析构 Widget —— 原生对象恰好被删除一次，且析构内部先 Invalidate
// 再 Delete（析构后 Widget 本体已不存在，Valid() 不可直接观察；
// 该顺序由“析构不再触发第二次删除”即新增项5钉死）
TEST_F(LvglWidgetTest, ActiveDestructDeletesNativeObjectExactlyOnce)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));

    auto root_obj = Native(*root);
    ASSERT_NE(root_obj, nullptr);
    ASSERT_EQ(lv_obj_get_child_count(static_cast<lv_obj_t *>(root_obj)), 1);

    child.reset(); // 主动析构

    EXPECT_EQ(backend_->delete_count_, 1);
    EXPECT_EQ(lv_obj_get_child_count(static_cast<lv_obj_t *>(root_obj)), 0); // 原生子对象确已消失
    EXPECT_TRUE(root->Valid());
}

// 新增项2：外部调用 lv_obj_delete() → Widget.Valid() 变为 false
TEST_F(LvglWidgetTest, ExternalLvObjDeleteInvalidatesWidget)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    ASSERT_TRUE(child->Valid());

    auto child_obj = Native(*child);
    ASSERT_NE(child_obj, nullptr);
    lv_obj_delete(static_cast<lv_obj_t *>(child_obj)); // 完全绕过 Widget 的外部删除

    EXPECT_FALSE(child->Valid()); // LV_EVENT_DELETE 回调把状态置无效
    EXPECT_TRUE(root->Valid());
}

// 新增项3：删除父 Widget → 子 Widget 的 Valid() 变为 false（经 LVGL 级联事件）
TEST_F(LvglWidgetTest, ParentDestructionInvalidatesChildViaLvgl)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto grandchild = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*child));

    root.reset(); // 一次 lv_obj_delete，LVGL 级联删除子孙

    EXPECT_EQ(backend_->delete_count_, 1);
    EXPECT_FALSE(child->Valid());
    EXPECT_FALSE(grandchild->Valid());
}

// 新增项4：父删除后访问子 Widget → 不访问 LVGL 对象（拿不到原生指针）
TEST_F(LvglWidgetTest, InvalidChildDoesNotExposeNativeObject)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));

    auto child_obj = Native(*child);
    ASSERT_NE(child_obj, nullptr);

    root.reset();

    EXPECT_FALSE(child->Valid());
    EXPECT_EQ(Native(*child), nullptr); // 已销毁的 lv_obj_t* 绝不外泄
}

// 新增项5：外部删除后析构 Widget → 不会对原生对象重复删除
TEST_F(LvglWidgetTest, DestructAfterExternalDeleteDoesNotDoubleDelete)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));

    auto child_obj = Native(*child);
    ASSERT_NE(child_obj, nullptr);

    lv_obj_delete(static_cast<lv_obj_t *>(child_obj)); // 外部删除，不经过后端计数
    ASSERT_EQ(backend_->delete_count_, 0);

    child.reset(); // Widget 析构：状态已无效 → 不应再调 Delete
    EXPECT_EQ(backend_->delete_count_, 0);

    root.reset();
    EXPECT_EQ(backend_->delete_count_, 1); // 只有根自己这一次
}

// LVGL 项6：SetPosition → lv_obj_get_x / lv_obj_get_y 返回预期值
TEST_F(LvglWidgetTest, SetPositionReachesLvglObject)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto *obj = static_cast<lv_obj_t *>(Native(*root));
    ASSERT_NE(obj, nullptr);

    root->SetPosition(30, 40);

    EXPECT_EQ(backend_->set_position_count_, 1);
    lv_obj_update_layout(obj); // set_pos 只写样式，coords 需布局刷新后才更新
    EXPECT_EQ(lv_obj_get_x(obj), 30);
    EXPECT_EQ(lv_obj_get_y(obj), 40);

    root->SetPosition(0, 0);
    lv_obj_update_layout(obj);
    EXPECT_EQ(lv_obj_get_x(obj), 0);
    EXPECT_EQ(lv_obj_get_y(obj), 0);
}

// LVGL 项7：SetSize → lv_obj_get_width / lv_obj_get_height 返回预期值
// 注意：根对象（CreateRoot，parent == nullptr）在 lv_obj_refr_size 中直接跳过，
// 尺寸保持屏幕大小；只有挂到父对象下的子对象才会应用 set_size 的值。
TEST_F(LvglWidgetTest, SetSizeReachesLvglObject)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto *root_obj = static_cast<lv_obj_t *>(Native(*root));
    ASSERT_NE(root_obj, nullptr);

    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto *child_obj = static_cast<lv_obj_t *>(Native(*child));
    ASSERT_NE(child_obj, nullptr);

    child->SetSize(120, 80);

    EXPECT_EQ(backend_->set_size_count_, 1);
    lv_obj_update_layout(child_obj); // set_size 只写样式，coords 需布局刷新后才更新
    EXPECT_EQ(lv_obj_get_width(child_obj), 120);
    EXPECT_EQ(lv_obj_get_height(child_obj), 80);

    // 根对象尺寸不受 set_size 影响（仍为屏幕大小）
    root->SetSize(200, 200);
    lv_obj_update_layout(root_obj);
    EXPECT_EQ(lv_obj_get_width(root_obj), 480);
    EXPECT_EQ(lv_obj_get_height(root_obj), 320);
}

// LVGL 项8：SetVisible(false) → LV_OBJ_FLAG_HIDDEN 置位；恢复后标志消失
TEST_F(LvglWidgetTest, SetVisibleTogglesLvglHiddenFlag)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto *obj = static_cast<lv_obj_t *>(Native(*root));
    ASSERT_NE(obj, nullptr);

    ASSERT_FALSE(lv_obj_is_hidden(obj));

    root->SetVisible(false);
    EXPECT_TRUE(lv_obj_is_hidden(obj));

    root->SetVisible(true);
    EXPECT_FALSE(lv_obj_is_hidden(obj));

    EXPECT_EQ(backend_->set_visible_count_, 2);
}

// LVGL 项9：SetOpacity → lv_obj_get_style_opa 返回预期值
TEST_F(LvglWidgetTest, SetOpacityReachesLvglStyle)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto *obj = static_cast<lv_obj_t *>(Native(*root));
    ASSERT_NE(obj, nullptr);

    root->SetOpacity(LV_OPA_TRANSP);
    EXPECT_EQ(lv_obj_get_style_opa(obj, LV_PART_MAIN), LV_OPA_TRANSP);

    root->SetOpacity(LV_OPA_COVER);
    EXPECT_EQ(lv_obj_get_style_opa(obj, LV_PART_MAIN), LV_OPA_COVER);

    EXPECT_EQ(backend_->set_opacity_count_, 2);
}

// 测试项9：SetPosition —— 参数透传到 Backend 并记录
TEST_F(WidgetTest, SetPositionPassesValuesToBackend)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    root.SetPosition(10, 20);

    EXPECT_EQ(backend_->set_position_count_, 1);
    ASSERT_EQ(backend_->positions_.count(root_obj), 1u);
    EXPECT_EQ(backend_->positions_[root_obj].x, 10);
    EXPECT_EQ(backend_->positions_[root_obj].y, 20);

    root.SetPosition(-5, 0); // 覆盖写
    EXPECT_EQ(backend_->set_position_count_, 2);
    EXPECT_EQ(backend_->positions_[root_obj].x, -5);
    EXPECT_EQ(backend_->positions_[root_obj].y, 0);
}

// 测试项10：SetSize —— 参数透传到 Backend 并记录
TEST_F(WidgetTest, SetSizePassesValuesToBackend)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    root.SetSize(100, 50);

    EXPECT_EQ(backend_->set_size_count_, 1);
    ASSERT_EQ(backend_->sizes_.count(root_obj), 1u);
    EXPECT_EQ(backend_->sizes_[root_obj].width, 100);
    EXPECT_EQ(backend_->sizes_[root_obj].height, 50);
}

// 测试项11：SetVisible —— 参数透传到 Backend 并记录
TEST_F(WidgetTest, SetVisiblePassesValueToBackend)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    root.SetVisible(false);
    root.SetVisible(true);

    EXPECT_EQ(backend_->set_visible_count_, 2);
    EXPECT_EQ(backend_->visibility_[root_obj], true); // 最后一次为 true
}

// 测试项12：SetOpacity —— 参数透传到 Backend 并记录
TEST_F(WidgetTest, SetOpacityPassesValueToBackend)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    root.SetOpacity(128);

    EXPECT_EQ(backend_->set_opacity_count_, 1);
    EXPECT_EQ(backend_->opacity_[root_obj], 128);
}

// 测试项13：Widget 已失效（原生对象被外部删除）后调用四个接口 —— 均抛异常
TEST_F(WidgetTest, SetPropertiesOnInvalidWidgetThrows)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    backend_->Delete(root_obj); // 外部删除 → delete 回调把 wrapper 置为失效
    ASSERT_FALSE(root.Valid());

    EXPECT_THROW(root.SetPosition(1, 2), std::runtime_error);
    EXPECT_THROW(root.SetSize(3, 4), std::runtime_error);
    EXPECT_THROW(root.SetVisible(false), std::runtime_error);
    EXPECT_THROW(root.SetOpacity(200), std::runtime_error);

    // 没有任何参数到达 Backend
    EXPECT_EQ(backend_->set_position_count_, 0);
    EXPECT_EQ(backend_->set_size_count_, 0);
    EXPECT_EQ(backend_->set_visible_count_, 0);
    EXPECT_EQ(backend_->set_opacity_count_, 0);
}

// 新增项6：Widget 持有 Font（KeepAlive 模拟 Label 持 Font），删除 Widget
// → FontResource 不提前释放，且释放发生在原生对象删除之后
TEST_F(WidgetTest, FontHeldByWidgetIsNotReleasedEarly)
{
    auto font_backend = std::make_shared<MockFontBackend>();
    auto runtime = std::make_shared<ui::RuntimeState>(); // FontManager 需要 RuntimeState
    ui::FontManager fm(font_backend, runtime);

    ui::FontFamily family;
    family.name = "Noto";
    family.faces.push_back({ui::FontStyle::Normal, "/fonts/a.ttf"});
    ASSERT_TRUE(fm.RegisterFamily(family));

    ui::FontDescriptor desc;
    desc.family = "Noto";
    desc.size = 24;
    auto font = fm.GetFont(desc); // 外部句柄，测试结束前一直持有
    ASSERT_TRUE(font.has_value());
    ASSERT_EQ(font_backend->live_count_, 1);
    ASSERT_EQ(runtime->ResourceCount(), 1u); // FontData 自带一份 RuntimeResource

    TestWidget root(backend_, runtime_);
    {
        TestWidget child(static_cast<ui::Widget &>(root));
        // 模拟 Label 持有 Font：以 Tracker 持一份 Font 拷贝并挂到 Widget 上
        auto tracker = std::make_shared<FontHolderTracker>(std::make_shared<ui::Font>(*font), backend_->log_);
        child.SetNativeFont(FakeNativeFont(), std::static_pointer_cast<void>(tracker));
    } // child 析构：先删原生对象，后释放 Font 拷贝

    // 顺序：hold_font → delete → release_font（原生对象删除先于 Font 释放）
    ASSERT_EQ(backend_->log_.size(), 3u);
    EXPECT_EQ(backend_->log_[0], "hold_font");
    EXPECT_EQ(backend_->log_[1], "delete");
    EXPECT_EQ(backend_->log_[2], "release_font");

    // 外部仍持有 Font 句柄 → FontResource 未被释放（不提前释放）
    EXPECT_EQ(font_backend->live_count_, 1);
    EXPECT_EQ(font->Size(), 24);

    font.reset(); // 外部句柄也释放后，资源才归零
    EXPECT_EQ(font_backend->live_count_, 0);
    EXPECT_EQ(runtime->ResourceCount(), 0u); // 令牌随 FontData 一起归还
}

// =====================================================================
// Widget 尺寸模型（SizePolicy / RequestedSize / Measure）
// =====================================================================

// 尺寸项1：默认 SizePolicy —— horizontal / vertical 均为 Fixed
TEST_F(WidgetTest, DefaultSizePolicyIsFixed)
{
    TestWidget root(backend_, runtime_);

    auto policy = root.SizePolicy();
    EXPECT_EQ(policy.horizontal, ui::SizeMode::Fixed);
    EXPECT_EQ(policy.vertical, ui::SizeMode::Fixed);
    EXPECT_EQ(policy, ui::SizePolicy{}); // 与默认构造值一致
}

// 尺寸项2：SetSizePolicy —— 设置后 SizePolicy() 返回一致
TEST_F(WidgetTest, SetSizePolicyRoundTrips)
{
    TestWidget root(backend_, runtime_);

    ui::SizePolicy policy;
    policy.horizontal = ui::SizeMode::WrapContent;
    policy.vertical = ui::SizeMode::Fill;
    root.SetSizePolicy(policy);

    EXPECT_EQ(root.SizePolicy(), policy);
    EXPECT_EQ(root.SizePolicy().horizontal, ui::SizeMode::WrapContent);
    EXPECT_EQ(root.SizePolicy().vertical, ui::SizeMode::Fill);

    // 单轴修改：另一轴保持原值
    ui::SizePolicy mixed;
    mixed.horizontal = ui::SizeMode::Fixed;
    mixed.vertical = ui::SizeMode::WrapContent;
    root.SetSizePolicy(mixed);
    EXPECT_EQ(root.SizePolicy(), mixed);
}

// 尺寸项3：默认 RequestedSize —— {0, 0}
TEST_F(WidgetTest, DefaultRequestedSizeIsZero)
{
    TestWidget root(backend_, runtime_);

    EXPECT_EQ(root.RequestedSize(), ui::Size{});
    EXPECT_EQ(root.RequestedSize().width, 0);
    EXPECT_EQ(root.RequestedSize().height, 0);
}

// 尺寸项4：SetSize —— RequestedSize 正确更新（C++ 侧），且后端调用不受影响
TEST_F(WidgetTest, SetSizeUpdatesRequestedSize)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    root.SetSize(120, 80);

    EXPECT_EQ(root.RequestedSize(), (ui::Size{120, 80}));
    EXPECT_EQ(root.RequestedSize().width, 120);
    EXPECT_EQ(root.RequestedSize().height, 80);

    // 覆盖写
    root.SetSize(10, 20);
    EXPECT_EQ(root.RequestedSize(), (ui::Size{10, 20}));

    // 后端照常收到调用（尺寸模型不拦截 SetSize 的透传）
    EXPECT_EQ(backend_->set_size_count_, 2);
    EXPECT_EQ(backend_->sizes_[root_obj].width, 10);
    EXPECT_EQ(backend_->sizes_[root_obj].height, 20);
}

// 尺寸项5：SetSize —— native object 尺寸仍正常更新（真实 LVGL）
// 注意：根对象（parent == nullptr）的 set_size 被 lv_obj_refr_size 跳过，
// 尺寸验证用子对象；RequestedSize 与 native 尺寸保持一致。
TEST_F(LvglWidgetTest, SetSizeStillUpdatesNativeObject)
{
    auto root = std::make_unique<TestWidget>(backend_, runtime_);
    auto child = std::make_unique<TestWidget>(static_cast<ui::Widget &>(*root));
    auto *child_obj = static_cast<lv_obj_t *>(Native(*child));
    ASSERT_NE(child_obj, nullptr);

    child->SetSize(120, 80);

    lv_obj_update_layout(child_obj); // set_size 只写样式，coords 需布局刷新
    EXPECT_EQ(lv_obj_get_width(child_obj), 120);
    EXPECT_EQ(lv_obj_get_height(child_obj), 80);
    EXPECT_EQ(child->RequestedSize(), (ui::Size{120, 80})); // C++ 侧同步更新
}

// 尺寸项6：Measure 默认实现 —— 返回 {0, 0}
TEST_F(WidgetTest, MeasureDefaultReturnsZero)
{
    TestWidget root(backend_, runtime_);

    EXPECT_EQ(root.Measure((ui::Size{200, 100})), ui::Size{});
    EXPECT_EQ(root.Measure((ui::Size{0, 0})), ui::Size{});
}

// 尺寸项7：Measure 虚函数分发 —— 子类覆盖 MeasureContent 后返回子类结果
TEST_F(WidgetTest, MeasureDispatchesToOverride)
{
    MeasuredWidget w(backend_, runtime_);

    // available 原样传入子类（宽高各减半），验证分发 + 参数透传
    EXPECT_EQ(w.Measure((ui::Size{100, 60})), (ui::Size{50, 30}));
    EXPECT_EQ(w.Measure((ui::Size{99, 1})), (ui::Size{49, 0})); // 整数除法向下取整

    // 基类默认实现不受影响
    TestWidget plain(backend_, runtime_);
    EXPECT_EQ(plain.Measure((ui::Size{100, 60})), ui::Size{});
}

// 尺寸项8：Widget Invalidate —— 不影响 C++ 侧已保存的尺寸状态
// （native 被外部删除后 State 失效，但 size_policy / requested_size 仍可读）
TEST_F(WidgetTest, InvalidateKeepsSizePolicyAndRequestedSize)
{
    TestWidget root(backend_, runtime_);
    auto root_obj = backend_->last_created_;

    ui::SizePolicy policy;
    policy.horizontal = ui::SizeMode::Fill;
    policy.vertical = ui::SizeMode::WrapContent;
    root.SetSizePolicy(policy);
    root.SetSize(64, 32);

    backend_->Delete(root_obj); // 外部删除 → delete 回调触发 Invalidate
    ASSERT_FALSE(root.Valid());

    // 尺寸状态是 C++ 侧数据，Invalidate 不清除
    EXPECT_EQ(root.SizePolicy(), policy);
    EXPECT_EQ(root.RequestedSize(), (ui::Size{64, 32}));

    // 但写入接口在失效后仍然拒绝（与项13 一致）
    EXPECT_THROW(root.SetSizePolicy(ui::SizePolicy{}), std::runtime_error);
    EXPECT_THROW(root.SetSize(1, 1), std::runtime_error);
    EXPECT_EQ(root.SizePolicy(), policy);    // 异常后状态不变
    EXPECT_EQ(root.RequestedSize(), (ui::Size{64, 32}));
}

// =====================================================================
// 第三组：Screen / ScreenManager
// =====================================================================

class ScreenManagerTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        backend_ = std::make_shared<MockWidgetBackend>();
        runtime_ = std::make_shared<ui::RuntimeState>(); // ScreenManager 需要 RuntimeState
        manager_ = std::make_unique<ui::ScreenManager>(backend_, runtime_);
    }

    std::shared_ptr<ui::RuntimeState> runtime_;
    std::shared_ptr<MockWidgetBackend> backend_;
    std::unique_ptr<ui::ScreenManager> manager_;
};

// 测试项1：创建两个不同名称的 Screen —— 成功
TEST_F(ScreenManagerTest, CreateTwoScreensWithDifferentNames)
{
    ui::Screen &a = manager_->Create("A");
    ui::Screen &b = manager_->Create("B");

    EXPECT_NE(&a, &b);
    EXPECT_TRUE(a.Valid());
    EXPECT_TRUE(b.Valid());
    EXPECT_EQ(backend_->create_root_count_, 2);
    EXPECT_EQ(manager_->Find("A"), &a);
    EXPECT_EQ(manager_->Find("B"), &b);
}

// 测试项2：创建重复名称的 Screen —— 抛 std::invalid_argument
TEST_F(ScreenManagerTest, CreateDuplicateNameThrows)
{
    manager_->Create("A");

    EXPECT_THROW(manager_->Create("A"), std::invalid_argument);
    EXPECT_EQ(backend_->create_root_count_, 1); // 没有创建多余的原生对象
    EXPECT_EQ(backend_->live_.size(), 1u);
}

// 测试项3：查找不存在的 Screen —— 返回 nullptr
TEST_F(ScreenManagerTest, FindUnknownScreenReturnsNullptr)
{
    manager_->Create("A");

    EXPECT_EQ(manager_->Find("NoSuchScreen"), nullptr);
    EXPECT_EQ(manager_->Find(""), nullptr);

    const ui::ScreenManager &const_manager = *manager_;
    EXPECT_EQ(const_manager.Find("NoSuchScreen"), nullptr);
}

// 测试项4：加载已注册的 Screen —— Load 成功，Active() 返回对应 Screen
TEST_F(ScreenManagerTest, LoadRegisteredScreenBecomesActive)
{
    ui::Screen &a = manager_->Create("A");
    ui::Screen &b = manager_->Create("B");

    EXPECT_EQ(manager_->Active(), nullptr); // 初始无活动 Screen

    ASSERT_TRUE(manager_->Load("A"));
    EXPECT_EQ(manager_->Active(), &a);
    ASSERT_EQ(backend_->loaded_.size(), 1u);
    EXPECT_EQ(backend_->loaded_[0], Native(a));

    ASSERT_TRUE(manager_->Load("B"));
    EXPECT_EQ(manager_->Active(), &b);
    EXPECT_EQ(backend_->load_count_, 2);
}

// 测试项5：加载不存在的 Screen —— 返回 false，Active 不变
TEST_F(ScreenManagerTest, LoadUnknownScreenReturnsFalse)
{
    ui::Screen &a = manager_->Create("A");
    ASSERT_TRUE(manager_->Load("A"));

    EXPECT_FALSE(manager_->Load("NoSuchScreen"));
    EXPECT_EQ(manager_->Active(), &a);
    EXPECT_EQ(backend_->load_count_, 1); // 没有额外的加载调用
}

// 测试项6：删除当前活动 Screen —— 返回 false
TEST_F(ScreenManagerTest, RemoveActiveScreenReturnsFalse)
{
    manager_->Create("A");
    ASSERT_TRUE(manager_->Load("A"));

    EXPECT_FALSE(manager_->Remove("A"));
    EXPECT_NE(manager_->Find("A"), nullptr); // 仍然注册
    EXPECT_NE(manager_->Active(), nullptr);
    EXPECT_EQ(backend_->delete_count_, 0);
}

// 测试项7：加载另一个 Screen 后删除原 Screen —— 成功
TEST_F(ScreenManagerTest, RemovePreviousScreenAfterSwitchingActive)
{
    ui::Screen &a = manager_->Create("A");
    ui::Screen &b = manager_->Create("B");

    ASSERT_TRUE(manager_->Load("A"));
    ASSERT_TRUE(manager_->Load("B")); // A 不再是活动 Screen

    const auto a_obj = Native(a);
    EXPECT_TRUE(manager_->Remove("A"));
    EXPECT_EQ(manager_->Find("A"), nullptr);
    EXPECT_EQ(manager_->Active(), &b);
    EXPECT_TRUE(b.Valid());
    // 注意：a 是 manager 内部 unique_ptr 持有的 Screen 的引用，Remove 后已悬垂，
    // 不可再访问；改从后端观察原生对象确实被删除
    EXPECT_FALSE(backend_->IsLive(a_obj));
    EXPECT_EQ(backend_->delete_count_, 1); // A 的原生对象已删除
}

// 测试项8：LVGL 外部删除活动 Screen —— Active() 返回 nullptr
TEST_F(ScreenManagerTest, ExternalDeleteOfActiveScreenClearsActive)
{
    ui::Screen &a = manager_->Create("A");
    ASSERT_TRUE(manager_->Load("A"));
    ASSERT_EQ(manager_->Active(), &a);

    // 外部直接删除原生对象（走 LVGL 的级联/事件路径，由 mock 模拟触发删除回调）
    backend_->Delete(Native(a));

    EXPECT_FALSE(a.Valid());
    EXPECT_EQ(manager_->Active(), nullptr);
}

// 测试项9：删除已经被 LVGL 删除的 Screen wrapper —— 不发生重复删除
TEST_F(ScreenManagerTest, RemoveAlreadyDeletedScreenDoesNotDoubleDelete)
{
    ui::Screen &a = manager_->Create("A");
    ASSERT_TRUE(manager_->Load("A"));

    backend_->Delete(Native(a)); // LVGL 侧已删除
    ASSERT_FALSE(a.Valid());

    EXPECT_TRUE(manager_->Remove("A")); // 允许移除，因为已失效
    EXPECT_EQ(manager_->Find("A"), nullptr);
    EXPECT_EQ(backend_->delete_count_, 1); // 只有外部那一次，没有重复删除
    EXPECT_EQ(manager_->Active(), nullptr);
}

// 测试项10：ScreenManager 析构 —— 所有仍有效的 Screen 被销毁
TEST_F(ScreenManagerTest, ManagerDestructionDeletesAllScreens)
{
    manager_->Create("A");
    manager_->Create("B");
    manager_->Create("C");
    ASSERT_EQ(backend_->live_.size(), 3u);

    manager_.reset();

    EXPECT_EQ(backend_->delete_count_, 3); // 每个有效 Screen 恰好删除一次
    EXPECT_TRUE(backend_->live_.empty());

    // 已由 LVGL 删除的 Screen 不应在析构时再删一次
    auto backend2 = std::make_shared<MockWidgetBackend>();
    {
        ui::ScreenManager m2(backend2, runtime_);
        ui::Screen &d = m2.Create("D");
        backend2->Delete(Native(d)); // 外部删除
        EXPECT_EQ(backend2->delete_count_, 1);
    }
    EXPECT_EQ(backend2->delete_count_, 1); // 析构没有重复删除
}

// 测试项11：Clear —— 销毁所有 Screen，token 全部归还
TEST_F(ScreenManagerTest, ClearDeletesAllScreens)
{
    manager_->Create("A");
    manager_->Create("B");
    manager_->Create("C");

    EXPECT_EQ(runtime_->ResourceCount(), 3u);

    manager_->Clear();

    EXPECT_EQ(backend_->delete_count_, 3);
    EXPECT_TRUE(backend_->live_.empty());
    EXPECT_EQ(runtime_->ResourceCount(), 0u);

    EXPECT_EQ(manager_->Find("A"), nullptr);
    EXPECT_EQ(manager_->Find("B"), nullptr);
    EXPECT_EQ(manager_->Find("C"), nullptr);
    EXPECT_EQ(manager_->Active(), nullptr);

    // Clear 只是释放 Screen，Runtime 仍在 Running
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Running);
}

// 测试项12：Clear 可以重复调用（幂等）
TEST_F(ScreenManagerTest, ClearCanBeCalledRepeatedly)
{
    manager_->Create("A");

    manager_->Clear();
    manager_->Clear();

    EXPECT_EQ(backend_->delete_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Running);
}

// 测试项13：Clear 后允许重新创建 —— Clear 不意味着 Runtime 进入 Shutdown
TEST_F(ScreenManagerTest, CanCreateScreensAfterClear)
{
    manager_->Create("A");
    manager_->Clear();

    // Runtime 状态未被 Clear 触碰：仍可创建，TryStop 也不会因 Clear 而放行
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Running);
    EXPECT_FALSE(runtime_->TryStop()); // 未 BeginShutdown，不允许停止

    auto &screen = manager_->Create("B");

    EXPECT_TRUE(screen.Valid());
    EXPECT_EQ(manager_->Find("A"), nullptr);
    EXPECT_EQ(manager_->Find("B"), &screen);
    EXPECT_EQ(runtime_->ResourceCount(), 1u);
}

// =====================================================================
// 第四组：Container 层级
// =====================================================================

class ContainerTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        backend_ = std::make_shared<MockWidgetBackend>();
        runtime_ = std::make_shared<ui::RuntimeState>(); // ScreenManager 需要 RuntimeState
        manager_ = std::make_unique<ui::ScreenManager>(backend_, runtime_);
    }

    // 父级 State 的 Children 数量（关系树测试辅助）
    // State() 返回引用且 state_ 为空时抛异常；Container 构造成功后 state_ 必然存在
    static size_t parent_state_children_count(const ui::Container &parent)
    {
        return ui::LvglWidgetAccess::State(parent).Children().size();
    }

    std::shared_ptr<ui::RuntimeState> runtime_;
    std::shared_ptr<MockWidgetBackend> backend_;
    std::unique_ptr<ui::ScreenManager> manager_;
};

// 测试项1：在 Screen 下创建 Container —— 成功
TEST_F(ContainerTest, CreateContainerUnderScreen)
{
    ui::Screen &screen = manager_->Create("S");

    ui::Container container(screen);

    EXPECT_TRUE(container.Valid());
    EXPECT_EQ(backend_->parents_.size(), 1u);
    EXPECT_EQ(backend_->parents_[0], Native(screen)); // 父对象即 Screen 的原生对象
    EXPECT_EQ(backend_->live_.size(), 2u);
}

// 测试项2：在 Container 下创建 Container —— 成功（可嵌套）
TEST_F(ContainerTest, CreateContainerUnderContainer)
{
    ui::Screen &screen = manager_->Create("S");
    ui::Container outer(screen);

    ui::Container inner(static_cast<ui::Widget &>(outer));

    EXPECT_TRUE(outer.Valid());
    EXPECT_TRUE(inner.Valid());
    ASSERT_EQ(backend_->parents_.size(), 2u);
    EXPECT_EQ(backend_->parents_[0], Native(screen));
    EXPECT_EQ(backend_->parents_[1], Native(outer));
    EXPECT_EQ(backend_->live_.size(), 3u);
}

// 测试项3：使用已失效的父 Widget 创建 Container —— 抛出异常
TEST_F(ContainerTest, CreateContainerWithInvalidParentThrows)
{
    ui::Screen &screen = manager_->Create("S");
    auto container = std::make_unique<ui::Container>(screen);
    ASSERT_TRUE(container->Valid());

    backend_->Delete(Native(*container)); // 父失效
    ASSERT_FALSE(container->Valid());

    const int before = backend_->create_count_;
    EXPECT_THROW(ui::Container child(static_cast<ui::Widget &>(*container)), std::invalid_argument);
    EXPECT_EQ(backend_->create_count_, before); // 没有产生新的原生对象
}

// 测试项4：删除父 Container —— 子 Container 的 Valid() 变为 false
TEST_F(ContainerTest, DeletingParentContainerInvalidatesChild)
{
    ui::Screen &screen = manager_->Create("S");
    auto outer = std::make_unique<ui::Container>(screen);
    auto inner = std::make_unique<ui::Container>(static_cast<ui::Widget &>(*outer));
    ASSERT_TRUE(inner->Valid());

    outer.reset(); // 删除父

    EXPECT_FALSE(inner->Valid());
}

// 测试项5：删除 Screen —— 所有后代 Container 失效
TEST_F(ContainerTest, DeletingScreenInvalidatesAllDescendantContainers)
{
    ui::Screen &screen = manager_->Create("S");
    ui::Container outer(screen);
    ui::Container inner(static_cast<ui::Widget &>(outer));

    ASSERT_TRUE(outer.Valid());
    ASSERT_TRUE(inner.Valid());

    EXPECT_TRUE(manager_->Remove("S"));

    EXPECT_FALSE(outer.Valid());
    EXPECT_FALSE(inner.Valid());
}

// 测试项6：删除已失效的 Container wrapper —— 不重复删除 LVGL 对象
TEST_F(ContainerTest, DeletingInvalidatedContainerDoesNotDoubleDelete)
{
    ui::Screen &screen = manager_->Create("S");
    auto container = std::make_unique<ui::Container>(screen);

    backend_->Delete(Native(*container)); // 原生对象先被删掉
    ASSERT_FALSE(container->Valid());
    ASSERT_EQ(backend_->delete_count_, 1);

    container.reset(); // 再析构 wrapper

    EXPECT_EQ(backend_->delete_count_, 1); // 没有第二次 Delete
}

// =====================================================================
// 第五组：WidgetState 关系树（Owner / Parent / Children / Invalidate）
// 通过 LvglWidgetAccess 的 friend 权限直接观察 WidgetState
// =====================================================================

// 关系项1：ParentChildRegistration —— 父级 Children 能找到子级 State
TEST_F(ContainerTest, ParentChildRegistration)
{
    ui::Screen &screen = manager_->Create("S");
    auto parent = std::make_unique<ui::Container>(screen);
    auto child = std::make_unique<ui::Container>(static_cast<ui::Widget &>(*parent));

    auto &parent_state = ui::LvglWidgetAccess::State(*parent);
    auto &child_state = ui::LvglWidgetAccess::State(*child);

    auto children = parent_state.Children();
    ASSERT_EQ(children.size(), 1u);
    EXPECT_EQ(children[0].get(), &child_state); // 父级 Children 含子级 State

    auto back = child_state.Parent();
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back.get(), &parent_state); // 子级 Parent 指回父级 State

    // Owner 指向各自的 Widget wrapper
    EXPECT_EQ(parent_state.Owner(), parent.get());
    EXPECT_EQ(child_state.Owner(), child.get());
}

// 关系项2：ChildDestruction —— 子级析构后父级 Children 不再包含它
TEST_F(ContainerTest, ChildDestruction)
{
    ui::Screen &screen = manager_->Create("S");
    auto parent = std::make_unique<ui::Container>(screen);

    {
        auto child = std::make_unique<ui::Container>(static_cast<ui::Widget &>(*parent));
        ASSERT_EQ(parent_state_children_count(*parent), 1u);
    } // child 析构：~Widget → Delete → Invalidate → DetachFromParent

    EXPECT_EQ(parent_state_children_count(*parent), 0u);

    auto children = ui::LvglWidgetAccess::State(*parent).Children();
    EXPECT_TRUE(children.empty());
    EXPECT_TRUE(ui::LvglWidgetAccess::State(*parent).Valid()); // 父级自身不受影响
}

// 关系项3：ParentNativeDeletion —— 父级 native 删除后子级 State 失效
TEST_F(ContainerTest, ParentNativeDeletion)
{
    ui::Screen &screen = manager_->Create("S");
    auto parent = std::make_unique<ui::Container>(screen);
    auto child = std::make_unique<ui::Container>(static_cast<ui::Widget &>(*parent));
    auto &child_state = ui::LvglWidgetAccess::State(*child);

    backend_->Delete(Native(*parent)); // 外部删除父级 native → LVGL 级联删子级

    EXPECT_FALSE(child->Valid());
    EXPECT_FALSE(child_state.Valid()); // 子级 State 已失效
    EXPECT_EQ(child_state.Parent(), nullptr);
    EXPECT_EQ(child_state.Owner(), nullptr);

    // 失效子级已从父级 Children 中摘除（DetachFromParent → RemoveChild）
    auto &parent_state = ui::LvglWidgetAccess::State(*parent);
    EXPECT_TRUE(parent_state.Children().empty());
}

// 关系项4：OwnerInvalidation —— Widget 析构后 Owner 为空
TEST_F(ContainerTest, OwnerInvalidation)
{
    ui::Screen &screen = manager_->Create("S");
    auto child = std::make_unique<ui::Container>(screen);
    auto &child_state = ui::LvglWidgetAccess::State(*child);
    EXPECT_EQ(child_state.Owner(), child.get());

    child.reset(); // ~Widget → SetOwner(nullptr) → Delete → Invalidate

    // State 对象本身仍被 shared_ptr 持有（Widget 析构不销毁 state_），
    // 这里验证析构序列里 Owner 先被置空、Invalidate 后 Object/Owner 均为空
    EXPECT_FALSE(child_state.Valid());
    EXPECT_EQ(child_state.Owner(), nullptr);
}

// 关系项5：ParentInvalidation —— 父级失效后子级 Parent 为空
TEST_F(ContainerTest, ParentInvalidation)
{
    ui::Screen &screen = manager_->Create("S");
    auto parent = std::make_unique<ui::Container>(screen);
    auto child = std::make_unique<ui::Container>(static_cast<ui::Widget &>(*parent));
    auto &child_state = ui::LvglWidgetAccess::State(*child);
    ASSERT_NE(child_state.Parent(), nullptr);

    // 父级 wrapper 析构（native 级联删除子级 → 子级 State 先失效）
    parent.reset();

    EXPECT_FALSE(child->Valid());
    EXPECT_EQ(child_state.Parent(), nullptr); // 子级 Parent 已清空
    EXPECT_EQ(child_state.Owner(), nullptr);
}

// 关系项6：RepeatedInvalidation —— 多次 Invalidate 不崩溃
TEST_F(ContainerTest, RepeatedInvalidation)
{
    ui::Screen &screen = manager_->Create("S");
    auto container = std::make_unique<ui::Container>(screen);
    auto &state = ui::LvglWidgetAccess::State(*container);
    ASSERT_EQ(runtime_->ResourceCount(), 2u); // Screen + Container

    state.Invalidate(); // 第一次：正常失效，令牌归还
    EXPECT_FALSE(state.Valid());
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // 只剩 Screen

    state.Invalidate(); // 第二次：Valid() 为假直接返回，不崩溃、不重复释放令牌
    EXPECT_FALSE(state.Valid());
    EXPECT_EQ(runtime_->ResourceCount(), 1u);

    container.reset(); // ~Widget：state_ 已无效 → 跳过 Delete，只 SetOwner(nullptr)
    EXPECT_EQ(backend_->delete_count_, 0); // 原生对象没有再被删（手动 Invalidate 不触发 Delete）
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // 只剩 Screen 的令牌
}

// 关系项7（重点场景）：C++ wrapper 与 native object 生命周期不一致 ——
// 父级 wrapper 先析构（native 被级联删除），子级 wrapper 仍存活但已失效，
// 之后再析构子级 wrapper：整棵关系树安全，不重复删除、不泄漏令牌。
TEST_F(ContainerTest, ParentWrapperDestructsBeforeChildWrapper)
{
    ui::Screen &screen = manager_->Create("S");

    auto parent = std::make_unique<ui::Container>(screen);
    auto child = std::make_unique<ui::Label>(*parent);

    auto &child_state = ui::LvglWidgetAccess::State(*child);
    ASSERT_EQ(runtime_->ResourceCount(), 3u); // Screen + Container + Label

    parent.reset();

    // child wrapper 仍然存在，但 native object 已经被级联删除。
    EXPECT_FALSE(child->Valid());
    EXPECT_FALSE(child_state.Valid());
    EXPECT_EQ(child_state.Parent(), nullptr);
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // Container/Label 令牌经回调归还，只剩 Screen

    child.reset();

    EXPECT_EQ(runtime_->ResourceCount(), 1u); // 已失效的 wrapper 不再归还令牌
    EXPECT_EQ(backend_->delete_count_, 1);    // 只有 Container 的显式 Delete；Label 随 LVGL 级联，不经 Backend::Delete

    manager_->Remove("S");
    EXPECT_TRUE(backend_->live_.empty());     // Screen 删除后 live 集合清空
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}


// =====================================================================
// 第六组：Container Layout（SetLayout / Layout 所有权与生命周期）
// =====================================================================

// Layout 项1：新建 Container —— Layout() 返回 nullptr（含 const 重载）
TEST_F(ContainerTest, NewContainerHasNoLayout)
{
    ui::Screen &screen = manager_->Create("S");
    ui::Container container(screen);

    EXPECT_EQ(container.Layout(), nullptr);

    const ui::Container &const_container = container;
    EXPECT_EQ(const_container.Layout(), nullptr); // const 重载同样可用
}

// Layout 项2：SetLayout 后能够获取同一个 Layout 对象
TEST_F(ContainerTest, SetLayoutReturnsSameObject)
{
    ui::Screen &screen = manager_->Create("S");
    ui::Container container(screen);

    int destroyed = 0;
    auto layout = std::make_unique<TestLayout>(destroyed);
    auto *raw = layout.get();

    container.SetLayout(std::move(layout));

    EXPECT_EQ(container.Layout(), raw); // 取回同一个对象
    EXPECT_FALSE(layout);               // 所有权已移入 Container
    EXPECT_EQ(destroyed, 0);            // 没有意外析构

    const ui::Container &const_container = container;
    EXPECT_EQ(const_container.Layout(), raw); // const 访问返回同一指针
}

// Layout 项3：替换 Layout 后，旧 Layout 被析构
TEST_F(ContainerTest, ReplacingLayoutDestroysOldOne)
{
    ui::Screen &screen = manager_->Create("S");

    int destroyed = 0;
    {
        ui::Container container(screen);

        auto first = std::make_unique<TestLayout>(destroyed);
        auto *first_raw = first.get();
        container.SetLayout(std::move(first));
        EXPECT_EQ(container.Layout(), first_raw);

        auto second = std::make_unique<TestLayout>(destroyed);
        auto *second_raw = second.get();
        container.SetLayout(std::move(second)); // 替换

        EXPECT_EQ(container.Layout(), second_raw);
        EXPECT_EQ(destroyed, 1); // 旧 Layout 在替换时立即析构
    } // container 析构

    EXPECT_EQ(destroyed, 2); // 第二个 Layout 随 Container 一起析构
}

// Layout 项4：SetLayout(nullptr) 能够移除 Layout
TEST_F(ContainerTest, SetLayoutNullptrRemovesLayout)
{
    ui::Screen &screen = manager_->Create("S");
    ui::Container container(screen);

    int destroyed = 0;
    auto first = std::make_unique<TestLayout>(destroyed);
    auto *first_raw = first.get();
    container.SetLayout(std::move(first));
    ASSERT_EQ(container.Layout(), first_raw);

    container.SetLayout(nullptr); // 移除

    EXPECT_EQ(container.Layout(), nullptr);
    EXPECT_EQ(destroyed, 1); // 旧 Layout 立即析构
}

// Layout 项5：Container 析构时，Layout 被正确析构
TEST_F(ContainerTest, ContainerDestructionDestroysLayout)
{
    ui::Screen &screen = manager_->Create("S");

    int destroyed = 0;
    {
        ui::Container container(screen);
        auto layout = std::make_unique<TestLayout>(destroyed);
        container.SetLayout(std::move(layout));
        EXPECT_EQ(destroyed, 0);
    } // container 离开作用域

    EXPECT_EQ(destroyed, 1); // Layout 随 Container 一起析构
}
