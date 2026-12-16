#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include "ui/context/ui_context.hpp"
#include "ui/font/font_backend.hpp"
#include "ui/font/font_manager.hpp"
#include "ui/widget/screen.hpp"
#include "ui/widget/screen_manager.hpp"
#include "ui/widget/widget.hpp"

#include "widget/widget_backend.hpp"

namespace
{
    // 统计信息独立于后端对象存放：后端被释放后仍可断言它的调用次数
    struct WidgetStats
    {
        int create_root_count{0};
        int create_count{0};
        int delete_count{0};
        int callback_count{0};
        int load_count{0};
        std::set<ui::NativeWidget> live;
    };

    struct FontStats
    {
        int create_count{0};
        int live_count{0};
        std::vector<std::string> paths;
    };

    // 假 NativeWidget：递增整数，从不解引用，只做身份比较与存活集合
    // Delete 模拟 LVGL 级联语义：对子树中每个已注册回调的对象触发 delete 回调
    class TrackingWidgetBackend : public ui::WidgetBackend
    {
    public:
        TrackingWidgetBackend(WidgetStats &stats, std::vector<std::string> &log)
            : stats_(stats), log_(log)
        {
        }

        ~TrackingWidgetBackend() override
        {
            log_.push_back("~widget_backend");
        }

        ui::NativeWidget CreateRoot() override
        {
            ++stats_.create_root_count;
            return Alloc();
        }

        ui::NativeWidget Create(ui::WidgetType type, ui::NativeWidget parent) override
        {
            ++stats_.create_count;
            types_.push_back(type);
            parents_.push_back(parent);
            return Alloc(parent);
        }

        bool SetDeleteCallback(ui::NativeWidget object, std::function<void()> callback) override
        {
            if (!object || !callback)
                return false;

            callbacks_[object] = std::move(callback);
            ++stats_.callback_count;
            return true;
        }

        void LoadScreen(ui::NativeWidget screen) override
        {
            ++stats_.load_count;
            loaded_.push_back(screen);
        }

        void Delete(ui::NativeWidget object) noexcept override
        {
            ++stats_.delete_count;
            log_.push_back("delete");

            for (auto *item : SubtreeOf(object))
            {
                if (auto it = callbacks_.find(item); it != callbacks_.end())
                    it->second();

                stats_.live.erase(item);
            }
        }

        void SetText(ui::NativeWidget object, const char *text) override
        {
            texts_[object] = text ? text : "";
        }

        void SetFont(ui::NativeWidget object, ui::NativeFont font) override
        {
            fonts_[object] = font;
        }

        void SetPosition(ui::NativeWidget, int32_t, int32_t) override {}
        void SetSize(ui::NativeWidget, int32_t, int32_t) override {}
        void SetVisible(ui::NativeWidget, bool) override {}
        void SetOpacity(ui::NativeWidget, uint8_t) override {}

    private:
        ui::NativeWidget Alloc(ui::NativeWidget parent = nullptr)
        {
            auto *token = reinterpret_cast<ui::NativeWidget>(++seed_);
            stats_.live.insert(token);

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

        WidgetStats &stats_;
        std::vector<std::string> &log_;

        std::uintptr_t seed_{0};
        std::map<ui::NativeWidget, std::vector<ui::NativeWidget>> children_;
        std::map<ui::NativeWidget, std::function<void()>> callbacks_;
        std::map<ui::NativeWidget, std::string> texts_;
        std::map<ui::NativeWidget, ui::NativeFont> fonts_;
        std::vector<ui::NativeWidget> loaded_;
        std::vector<ui::NativeWidget> parents_;
        std::vector<ui::WidgetType> types_;
    };

    // FontResource：计数存活数量，析构时记一笔，用于观察 FontManager 的析构效果
    class CountingFontResource : public ui::FontResource
    {
    public:
        CountingFontResource(FontStats &stats, std::vector<std::string> &log)
            : stats_(stats), log_(log)
        {
            ++stats_.live_count;
        }

        ~CountingFontResource() override
        {
            --stats_.live_count;
            log_.push_back("release_font");
        }

    private:
        FontStats &stats_;
        std::vector<std::string> &log_;
    };

    class TrackingFontBackend : public ui::FontBackend
    {
    public:
        TrackingFontBackend(FontStats &stats, std::vector<std::string> &log)
            : stats_(stats), log_(log)
        {
        }

        ~TrackingFontBackend() override
        {
            log_.push_back("~font_backend");
        }

        std::unique_ptr<ui::FontResource> Create(const std::string &path,
            const ui::FontDescriptor &descriptor) override
        {
            ++stats_.create_count;
            stats_.paths.push_back(path);
            return std::make_unique<CountingFontResource>(stats_, log_);
        }

    private:
        FontStats &stats_;
        std::vector<std::string> &log_;
    };

    ui::FontFamily MakeFamily(const std::string &name, const std::string &path)
    {
        ui::FontFamily family;
        family.name = name;
        family.faces.push_back({ui::FontStyle::Normal, path});
        return family;
    }

    ui::FontDescriptor MakeDesc(const std::string &family, int32_t size = 24, int32_t weight = 400)
    {
        ui::FontDescriptor descriptor;
        descriptor.family = family;
        descriptor.size = size;
        descriptor.weight = weight;
        descriptor.style = ui::FontStyle::Normal;
        return descriptor;
    }
}

class UIContextTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        widget_backend_ = std::make_shared<TrackingWidgetBackend>(widget_stats_, log_);
        font_backend_ = std::make_shared<TrackingFontBackend>(font_stats_, log_);
    }

    // 观察数据先声明 → 后析构：后端/资源析构后依然可以断言
    std::vector<std::string> log_;
    WidgetStats widget_stats_;
    FontStats font_stats_;

    std::shared_ptr<TrackingWidgetBackend> widget_backend_;
    std::shared_ptr<TrackingFontBackend> font_backend_;

    // 日志中某个标记首次出现的位置（不存在返回 -1），用于断言析构顺序
    int IndexOfTag(const std::string &tag) const
    {
        auto it = std::find(log_.begin(), log_.end(), tag);
        return it == log_.end() ? -1 : static_cast<int>(it - log_.begin());
    }
};

// 补充项：UIContext 不可拷贝、不可移动
TEST(UIContextTraitTest, NonCopyableAndNonMovable)
{
    static_assert(!std::is_copy_constructible_v<ui::UIContext>);
    static_assert(!std::is_copy_assignable_v<ui::UIContext>);
    static_assert(!std::is_move_constructible_v<ui::UIContext>);
    static_assert(!std::is_move_assignable_v<ui::UIContext>);
    static_assert(std::is_destructible_v<ui::UIContext>);
}

// 测试项1：正常创建 —— 成功，且构造过程不创建原生对象、不创建字体资源
TEST_F(UIContextTest, CreateContextSucceeds)
{
    ui::UIContext context(widget_backend_, font_backend_);

    EXPECT_EQ(widget_stats_.create_root_count, 0);
    EXPECT_EQ(widget_stats_.create_count, 0);
    EXPECT_EQ(font_stats_.create_count, 0);
    EXPECT_EQ(font_stats_.live_count, 0);

    // 两个 Manager 都已就绪，可直接使用
    EXPECT_EQ(context.Screens().Find("NoSuchScreen"), nullptr);
    EXPECT_FALSE(context.Fonts().HasFamily("NoSuchFamily"));

    ASSERT_TRUE(context.Fonts().RegisterFamily(MakeFamily("Noto", "/fonts/noto.ttf")));
    ui::Screen &screen = context.Screens().Create("A");
    EXPECT_TRUE(screen.Valid());
}

// 测试项2：WidgetBackend 为空 —— 抛出 invalid_argument，且不留下半成品
TEST_F(UIContextTest, NullWidgetBackendThrows)
{
    std::shared_ptr<ui::WidgetBackend> null_widget_backend;

    EXPECT_THROW(ui::UIContext broken(null_widget_backend, font_backend_), std::invalid_argument);

    // 没有创建任何原生对象/字体资源，也没有 Manager 被构造出来
    EXPECT_EQ(widget_stats_.create_root_count, 0);
    EXPECT_EQ(widget_stats_.callback_count, 0);
    EXPECT_TRUE(widget_stats_.live.empty());
    EXPECT_EQ(font_stats_.create_count, 0);
    EXPECT_EQ(font_stats_.live_count, 0);
    EXPECT_EQ(IndexOfTag("~font_backend"), -1); // 后端仍存活（测试持有），无析构记录
    EXPECT_EQ(IndexOfTag("~widget_backend"), -1);
}

// 测试项3：FontBackend 为空 —— 抛出 invalid_argument，且不留下半成品
TEST_F(UIContextTest, NullFontBackendThrows)
{
    std::shared_ptr<ui::FontBackend> null_font_backend;

    EXPECT_THROW(ui::UIContext broken(widget_backend_, null_font_backend), std::invalid_argument);

    EXPECT_EQ(widget_stats_.create_root_count, 0);
    EXPECT_EQ(widget_stats_.callback_count, 0);
    EXPECT_TRUE(widget_stats_.live.empty());
    EXPECT_EQ(font_stats_.live_count, 0);
    EXPECT_EQ(IndexOfTag("~font_backend"), -1);
    EXPECT_EQ(IndexOfTag("~widget_backend"), -1);
}

// 补充项：两个后端都为空 —— 同样抛 invalid_argument
TEST_F(UIContextTest, BothBackendsNullThrow)
{
    EXPECT_THROW(ui::UIContext broken(nullptr, nullptr), std::invalid_argument);

    EXPECT_EQ(widget_stats_.create_root_count, 0);
    EXPECT_TRUE(widget_stats_.live.empty());
    EXPECT_EQ(font_stats_.live_count, 0);
    EXPECT_EQ(IndexOfTag("~font_backend"), -1);
    EXPECT_EQ(IndexOfTag("~widget_backend"), -1);
}

// 测试项4：Fonts() —— 返回可用（有效）的 FontManager
TEST_F(UIContextTest, FontsReturnsUsableFontManager)
{
    ui::UIContext context(widget_backend_, font_backend_);
    ASSERT_TRUE(context.Fonts().RegisterFamily(MakeFamily("Noto", "/fonts/noto.ttf")));

    EXPECT_TRUE(context.Fonts().HasFamily("Noto"));
    EXPECT_FALSE(context.Fonts().HasFamily("Other"));

    auto font = context.Fonts().GetFont(MakeDesc("Noto", 24));
    ASSERT_TRUE(font.has_value());
    EXPECT_TRUE(font->Valid());
    EXPECT_EQ(font->Size(), 24);
    EXPECT_EQ(font->Family(), "Noto");

    // 确实接在构造时传入的那个 FontBackend 上
    EXPECT_EQ(font_stats_.create_count, 1);
    ASSERT_EQ(font_stats_.paths.size(), 1u);
    EXPECT_EQ(font_stats_.paths[0], "/fonts/noto.ttf");
    EXPECT_EQ(font_stats_.live_count, 1);

    // const 访问器返回同一个 FontManager
    const ui::UIContext &const_context = context;
    EXPECT_EQ(&const_context.Fonts(), &context.Fonts());
    EXPECT_TRUE(const_context.Fonts().HasFamily("Noto"));
}

// 测试项5：Screens() —— 返回可用（有效）的 ScreenManager
TEST_F(UIContextTest, ScreensReturnsUsableScreenManager)
{
    ui::UIContext context(widget_backend_, font_backend_);

    ui::Screen &screen = context.Screens().Create("Home");

    EXPECT_TRUE(screen.Valid());
    EXPECT_EQ(widget_stats_.create_root_count, 1); // Screen 走 CreateRoot
    EXPECT_EQ(widget_stats_.callback_count, 1);    // 删除回调已注册
    EXPECT_EQ(context.Screens().Find("Home"), &screen);
    EXPECT_EQ(context.Screens().Find("Unknown"), nullptr);

    EXPECT_EQ(context.Screens().Active(), nullptr);
    ASSERT_TRUE(context.Screens().Load("Home"));
    EXPECT_EQ(context.Screens().Active(), &screen);
    EXPECT_EQ(widget_stats_.load_count, 1);

    // 重复名称仍按 ScreenManager 的规则报错
    EXPECT_THROW(context.Screens().Create("Home"), std::invalid_argument);

    // const 访问器返回同一个 ScreenManager
    const ui::UIContext &const_context = context;
    EXPECT_EQ(&const_context.Screens(), &context.Screens());
    EXPECT_EQ(const_context.Screens().Find("Home"), &screen);
}

// 测试项6：Context 析构 —— 两个 Manager 正确析构（Screen 与 Font 资源都被清理）
TEST_F(UIContextTest, ContextDestructionDestroysBothManagers)
{
    auto context = std::make_unique<ui::UIContext>(widget_backend_, font_backend_);

    ui::Screen &a = context->Screens().Create("A");
    ui::Screen &b = context->Screens().Create("B");
    ASSERT_TRUE(a.Valid());
    ASSERT_TRUE(b.Valid());
    ASSERT_EQ(widget_stats_.live.size(), 2u);

    auto missing = context->Fonts().GetFont(MakeDesc("Missing")); // 未注册 → 无资源
    EXPECT_FALSE(missing.has_value());

    ASSERT_TRUE(context->Fonts().RegisterFamily(MakeFamily("Noto", "/fonts/noto.ttf")));
    auto noto = context->Fonts().GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(noto.has_value());
    ASSERT_EQ(font_stats_.live_count, 1);

    context.reset(); // 两个 Manager 随 Context 析构

    // ScreenManager：两个 Screen 的原生对象各删除一次，无残留
    EXPECT_EQ(widget_stats_.delete_count, 2);
    EXPECT_TRUE(widget_stats_.live.empty());

    // FontManager：缓存不再持有 FontData，只剩测试手上的句柄；句柄释放后资源归零
    EXPECT_EQ(font_stats_.live_count, 1);
    noto.reset();
    EXPECT_EQ(font_stats_.live_count, 0);

    // 后端没有被误销毁（测试仍持有引用），也没有多余的原生调用
    EXPECT_EQ(font_stats_.create_count, 1);
    EXPECT_EQ(IndexOfTag("~font_backend"), -1);
    EXPECT_EQ(IndexOfTag("~widget_backend"), -1);
}

// 测试项7a：Backend 生命周期 —— Context 是唯一持有者时，析构后后端按预期释放
TEST_F(UIContextTest, BackendsReleasedWhenContextIsSoleOwner)
{
    std::weak_ptr<ui::WidgetBackend> widget_weak = widget_backend_;
    std::weak_ptr<ui::FontBackend> font_weak = font_backend_;

    {
        ui::UIContext context(widget_backend_, font_backend_);
        ui::Screen &screen = context.Screens().Create("A");
        EXPECT_TRUE(screen.Valid());

        widget_backend_.reset(); // 外部引用释放，只剩 Context 持有
        font_backend_.reset();

        EXPECT_FALSE(widget_weak.expired());
        EXPECT_FALSE(font_weak.expired());
    } // Context 析构：Manager 先析构，后端随后释放

    EXPECT_TRUE(widget_weak.expired());
    EXPECT_TRUE(font_weak.expired());

    // Screen 的原生对象删除发生在后端析构之前
    const int delete_index = IndexOfTag("delete");
    ASSERT_GE(delete_index, 0);
    EXPECT_EQ(delete_index, 0);
    EXPECT_LT(delete_index, IndexOfTag("~font_backend"));
    EXPECT_LT(delete_index, IndexOfTag("~widget_backend"));
    EXPECT_EQ(widget_stats_.delete_count, 1); // 只删除 Screen 原生对象这一次
    EXPECT_TRUE(widget_stats_.live.empty());
}

// 测试项7b：外部 Font 句柄存活时，Context 析构不会提前释放 FontBackend
TEST_F(UIContextTest, FontHandleKeepsFontBackendAliveAfterContextDestroyed)
{
    std::weak_ptr<ui::FontBackend> font_weak = font_backend_;
    std::optional<ui::Font> font; // 声明在 context 之前 → Context 先析构

    {
        ui::UIContext context(widget_backend_, font_backend_);
        ASSERT_TRUE(context.Fonts().RegisterFamily(MakeFamily("Noto", "/fonts/noto.ttf")));

        font = context.Fonts().GetFont(MakeDesc("Noto"));
        ASSERT_TRUE(font.has_value());

        font_backend_.reset(); // 外部引用释放，只剩 Context 与 FontData
        EXPECT_FALSE(font_weak.expired());
    } // Context 析构：FontManager / ScreenManager 均已销毁

    // FontData 自身持有 FontBackend 引用 → 后端与字体资源都还活着
    EXPECT_FALSE(font_weak.expired());
    EXPECT_EQ(font_stats_.live_count, 1);
    EXPECT_EQ(IndexOfTag("~font_backend"), -1);

    // Context 析构后 Runtime 进入 ShuttingDown，外部 Font 仍可正常销毁（CheckCanDestroy 允许）
    EXPECT_NO_THROW(font.reset());

    EXPECT_EQ(font_stats_.live_count, 0);
    EXPECT_TRUE(font_weak.expired());
    EXPECT_EQ(IndexOfTag("release_font"), IndexOfTag("~font_backend") - 1);
}

// 补充项：Context 各自持有独立的 Manager 实例，互不影响
TEST_F(UIContextTest, TwoContextsHaveIndependentManagers)
{
    ui::UIContext first(widget_backend_, font_backend_);
    ui::UIContext second(widget_backend_, font_backend_);

    EXPECT_NE(&first.Fonts(), &second.Fonts());
    EXPECT_NE(&first.Screens(), &second.Screens());

    ASSERT_TRUE(first.Fonts().RegisterFamily(MakeFamily("Noto", "/fonts/noto.ttf")));
    EXPECT_FALSE(first.Fonts().RegisterFamily(MakeFamily("Noto", "/fonts/other.ttf"))); // 同名拒绝
    EXPECT_TRUE(second.Fonts().RegisterFamily(MakeFamily("Noto", "/fonts/noto.ttf")));   // 互不影响

    ui::Screen &a = first.Screens().Create("A");
    EXPECT_EQ(second.Screens().Find("A"), nullptr);
    EXPECT_EQ(first.Screens().Find("A"), &a);
    EXPECT_TRUE(second.Screens().Create("A").Valid()); // 两个 Manager 的名字空间彼此独立

    EXPECT_EQ(widget_stats_.create_root_count, 2); // first/second 各一个 Screen
    EXPECT_EQ(font_stats_.create_count, 0);        // RegisterFamily 不创建字体资源
}

// ===== UIContext::Shutdown() =====

// Shutdown 项1：正常 Shutdown —— 清空两个 Manager 并停止 Runtime
TEST_F(UIContextTest, ShutdownClearsManagersAndStopsRuntime)
{
    ui::UIContext context(widget_backend_, font_backend_);

    ASSERT_TRUE(context.Fonts().RegisterFamily(
        MakeFamily("Noto", "/fonts/noto.ttf")));

    context.Screens().Create("A");
    context.Screens().Create("B");

    ASSERT_EQ(widget_stats_.live.size(), 2u);

    EXPECT_TRUE(context.Shutdown()); // 无字体资源 → TryStop 成功

    EXPECT_EQ(widget_stats_.delete_count, 2);
    EXPECT_TRUE(widget_stats_.live.empty());

    EXPECT_FALSE(context.Fonts().HasFamily("Noto"));
    EXPECT_FALSE(context.Fonts().RegisterFamily(
        MakeFamily("Other", "/fonts/other.ttf"))); // FontManager 已 Shutdown

    EXPECT_EQ(context.Screens().Find("A"), nullptr);
    EXPECT_EQ(context.Screens().Find("B"), nullptr);
    EXPECT_EQ(context.Screens().Active(), nullptr);

    // Runtime 已 Stopped：再创建 Screen 被拒绝
    EXPECT_THROW(context.Screens().Create("C"), std::logic_error);
}

// Shutdown 项2：外部 Font 阻止 Runtime 停止 —— 释放后再次 Shutdown 才完成
TEST_F(UIContextTest, ExternalFontDelaysShutdownCompletion)
{
    ui::UIContext context(widget_backend_, font_backend_);

    ASSERT_TRUE(context.Fonts().RegisterFamily(
        MakeFamily("Noto", "/fonts/noto.ttf")));

    auto font = context.Fonts().GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());

    EXPECT_FALSE(context.Shutdown()); // FontData 仍持有资源 → TryStop 失败

    EXPECT_EQ(widget_stats_.live.size(), 0u);
    EXPECT_EQ(font_stats_.live_count, 1);
    EXPECT_TRUE(font->Valid()); // ShuttingDown 中外部 Font 依然有效

    font.reset(); // ~FontData：CheckCanDestroy 允许 ShuttingDown，令牌归还

    EXPECT_TRUE(context.Shutdown()); // 资源归零 → 这次才真正停止
    EXPECT_EQ(font_stats_.live_count, 0);
}

// Shutdown 项3：重复 Shutdown —— 幂等，不重复删除资源
TEST_F(UIContextTest, ShutdownIsIdempotent)
{
    ui::UIContext context(widget_backend_, font_backend_);

    context.Screens().Create("A");

    EXPECT_TRUE(context.Shutdown());
    EXPECT_TRUE(context.Shutdown()); // Stopped 态再 Shutdown：BeginShutdown 不回退，TryStop 仍 true

    EXPECT_EQ(widget_stats_.delete_count, 1); // Screen 只被删除一次
    EXPECT_TRUE(widget_stats_.live.empty());
}
