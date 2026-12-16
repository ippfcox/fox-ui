#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "lvgl/lvgl.h"

#include "ui/font/font_manager.hpp"
#include "ui/widget/container.hpp"
#include "ui/widget/label.hpp"
#include "ui/widget/screen.hpp"
#include "ui/widget/widget.hpp"

#include "widget/widget_backend.hpp"

#include "lvgl/font/lvgl_font_access.hpp"
#include "lvgl/font/lvgl_font_resource.hpp"
#include "lvgl/widget/lvgl_widget_access.hpp"
#include "lvgl/widget/lvgl_widget_backend.hpp"

#include "core/runtime_state.hpp"

namespace
{
    bool g_lvgl_inited = false;

    // 真实 LVGL 后端 + 调用计数与顺序日志（LvglWidgetBackend 是 final，用组合委托）
    class RecordingLvglBackend : public ui::WidgetBackend
    {
    public:
        explicit RecordingLvglBackend(std::vector<std::string> &log) : log_(log)
        {
        }

        ui::NativeWidget CreateRoot() override
        {
            ++create_root_count_;
            return inner_.CreateRoot();
        }

        ui::NativeWidget Create(ui::WidgetType type, ui::NativeWidget parent) override
        {
            ++create_count_;
            types_.push_back(type);
            parents_.push_back(parent);
            return inner_.Create(type, parent);
        }

        bool SetDeleteCallback(ui::NativeWidget object, std::function<void()> callback) override
        {
            ++callback_count_;
            return inner_.SetDeleteCallback(object, std::move(callback));
        }

        void LoadScreen(ui::NativeWidget screen) override
        {
            ++load_count_;
            inner_.LoadScreen(screen);
        }

        void Delete(ui::NativeWidget object) noexcept override
        {
            ++delete_count_;
            log_.push_back("delete");
            inner_.Delete(object);
        }

        void SetText(ui::NativeWidget object, const char *text) override
        {
            ++set_text_count_;
            last_text_ = text ? text : "";
            log_.push_back("set_text");
            inner_.SetText(object, text);
        }

        void SetFont(ui::NativeWidget object, ui::NativeFont font) override
        {
            ++set_font_count_;
            last_font_ = font;
            log_.push_back("set_font");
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

        // 日志中某个标记首次出现的位置（不存在返回 -1），用于断言释放顺序
        int IndexOf(const std::string &tag) const
        {
            auto it = std::ranges::find(log_, tag);
            return it == log_.end() ? -1 : static_cast<int>(it - log_.begin());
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

        std::vector<ui::WidgetType> types_;
        std::vector<ui::NativeWidget> parents_;
        std::string last_text_;
        ui::NativeFont last_font_{nullptr};

    private:
        std::vector<std::string> &log_;
        ui::LvglWidgetBackend inner_;
    };

    // 包装真实 freetype lv_font_t 的 FontResource：统计存活数量并记录释放时刻
    class TrackingLvglFontResource : public ui::LvglFontResource
    {
    public:
        TrackingLvglFontResource(lv_font_t * font, int &live_count, std::vector<std::string> &log)
            : ui::LvglFontResource(font), live_count_(live_count), log_(log)
        {
            ++live_count_;
            log_.push_back("acquire_font");
        }

        ~TrackingLvglFontResource() override
        {
            --live_count_;
            log_.push_back("release_font");

            // lv_font_t 由基类 LvglFontResource 的析构负责释放，这里只统计/记录
        }

    private:
        int &live_count_;
        std::vector<std::string> &log_;
    };

    // 用仓库自带的 TTF（src/material/font）创建真实的 LVGL 字体资源
    class MaterialFontBackend : public ui::FontBackend
    {
    public:
        MaterialFontBackend(int &live_count, std::vector<std::string> &log)
            : live_count_(live_count), log_(log)
        {
        }

        std::unique_ptr<ui::FontResource> Create(const std::string &path,
            const ui::FontDescriptor &descriptor) override
        {
            ++create_count_;
            paths_.push_back(path);

            lv_font_info_t info;
            lv_freetype_init_font_info(&info);
            info.name = path.c_str();
            info.size = static_cast<uint32_t>(descriptor.size);
            info.weight = descriptor.weight;
            info.render_mode = LV_FREETYPE_FONT_RENDER_MODE_BITMAP;
            info.style = descriptor.style == ui::FontStyle::Italic
                             ? LV_FREETYPE_FONT_STYLE_ITALIC
                             : LV_FREETYPE_FONT_STYLE_NORMAL;

            lv_font_t *font = lv_freetype_font_create_with_info(&info);
            if (!font)
            {
                ++create_failed_count_;
                return nullptr;
            }

            return std::make_unique<TrackingLvglFontResource>(font, live_count_, log_);
        }

        int create_count_{0};
        int create_failed_count_{0};
        std::vector<std::string> paths_;

    private:
        int &live_count_;
        std::vector<std::string> &log_;
    };

    // 非 LVGL 后端的 FontResource：用于验证 Label 拒绝无法映射到 LVGL 的 Font
    class ForeignFontResource : public ui::FontResource
    {
    public:
        explicit ForeignFontResource(int &live_count) : live_count_(live_count)
        {
            ++live_count_;
        }

        ~ForeignFontResource() override
        {
            --live_count_;
        }

    private:
        int &live_count_;
    };

    class ForeignFontBackend : public ui::FontBackend
    {
    public:
        std::unique_ptr<ui::FontResource> Create(const std::string &path,
            const ui::FontDescriptor &descriptor) override
        {
            ++create_count_;
            return std::make_unique<ForeignFontResource>(live_count_);
        }

        int create_count_{0};
        int live_count_{0};
    };

    lv_obj_t * Native(const ui::Widget &widget)
    {
        return ui::LvglWidgetAccess::NativeObject(widget);
    }
}

// Label 测试：真实 LVGL 后端 + 真实 freetype 字体，观察点落在 lv_obj_t / lv_font_t 上
class LabelTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        if (!g_lvgl_inited)
        {
            lv_init(); // lv_init 内部会初始化 freetype（LV_USE_FREETYPE）
            lv_display_create(480, 320); // 无 flush 的假显示，仅做对象/样式操作
            g_lvgl_inited = true;
        }
    }

    void SetUp() override
    {
        backend_ = std::make_shared<RecordingLvglBackend>(log_);

        font_backend_ = std::make_shared<MaterialFontBackend>(font_live_count_, log_);
        runtime_ = std::make_shared<ui::RuntimeState>(); // FontManager 需要 RuntimeState
        font_manager_ = std::make_unique<ui::FontManager>(font_backend_, runtime_);

        // 测试依赖仓库自带的 TTF 素材，缺失时给出明确提示
        ASSERT_TRUE(std::filesystem::exists(MaterialFontPath())) << MaterialFontPath();
        ASSERT_TRUE(font_manager_->RegisterFamily(MakeFamily("Material", MaterialFontPath())));

        screen_ = std::make_unique<ui::Screen>(backend_, runtime_); // Screen 也占用一份令牌
    }

    void TearDown() override
    {
        screen_.reset();
        font_manager_.reset();
        font_backend_.reset();
    }

    static ui::FontFamily MakeFamily(const std::string &name, const std::string &path)
    {
        ui::FontFamily family;
        family.name = name;
        family.faces.push_back({ui::FontStyle::Normal, path});
        return family;
    }

    static std::string MaterialFontPath()
    {
        return std::string(FOX_TEST_MATERIAL_FONT_DIR) + "/Roboto-VariableFont_wdth,wght.ttf";
    }

    std::optional<ui::Font> GetFont(int32_t size, int32_t weight = 400)
    {
        ui::FontDescriptor descriptor;
        descriptor.family = "Material";
        descriptor.size = size;
        descriptor.weight = weight;
        descriptor.style = ui::FontStyle::Normal;
        return font_manager_->GetFont(descriptor);
    }

    // 当前生效在 LVGL 对象上的字体
    static const lv_font_t * StyleFont(const ui::Widget &widget)
    {
        auto *object = Native(widget);
        return object ? lv_obj_get_style_text_font(object, LV_PART_MAIN) : nullptr;
    }

    // log_ 先声明 → 后析构，保证资源析构时仍可写入顺序日志
    std::vector<std::string> log_;
    int font_live_count_{0};

    std::shared_ptr<ui::RuntimeState> runtime_;
    std::shared_ptr<RecordingLvglBackend> backend_;
    std::shared_ptr<MaterialFontBackend> font_backend_;
    std::unique_ptr<ui::FontManager> font_manager_;
    std::unique_ptr<ui::Screen> screen_;
};

// 测试项1：创建 Label —— 成功，原生对象是 lv_label 且挂在父对象下
TEST_F(LabelTest, CreateLabelSucceeds)
{
    ui::Label label(*screen_);

    EXPECT_TRUE(label.Valid());
    EXPECT_EQ(backend_->create_count_, 1);
    EXPECT_EQ(backend_->callback_count_, 2); // Screen + Label 各注册一次删除回调

    ASSERT_EQ(backend_->types_.size(), 1u);
    EXPECT_EQ(backend_->types_[0], ui::WidgetType::Label);
    ASSERT_EQ(backend_->parents_.size(), 1u);
    EXPECT_EQ(backend_->parents_[0], Native(*screen_));

    auto *label_obj = Native(label);
    ASSERT_NE(label_obj, nullptr);
    EXPECT_TRUE(lv_obj_check_type(label_obj, &lv_label_class));
    EXPECT_EQ(lv_obj_get_child_count(Native(*screen_)), 1);

    EXPECT_TRUE(label.Text().empty());
    EXPECT_FALSE(label.Font().Valid());
}

// 测试项2：设置文本 —— LVGL 显示对应文本
TEST_F(LabelTest, SetTextShowsTextInLvgl)
{
    ui::Label label(*screen_);
    auto *label_obj = Native(label);
    ASSERT_NE(label_obj, nullptr);

    label.SetText("Hello FoxUI");

    EXPECT_EQ(label.Text(), "Hello FoxUI");
    const char *lv_text = lv_label_get_text(label_obj);
    ASSERT_NE(lv_text, nullptr);
    EXPECT_STREQ(lv_text, "Hello FoxUI");

    EXPECT_EQ(backend_->set_text_count_, 1);
    EXPECT_EQ(backend_->last_text_, "Hello FoxUI");
}

// 测试项3：更新文本 —— 旧内容被替换，内容正确更新
TEST_F(LabelTest, UpdateTextReplacesPreviousContent)
{
    ui::Label label(*screen_);
    auto *label_obj = Native(label);
    ASSERT_NE(label_obj, nullptr);

    label.SetText("first");
    EXPECT_STREQ(lv_label_get_text(label_obj), "first");

    label.SetText("second line");
    EXPECT_EQ(label.Text(), "second line");
    EXPECT_STREQ(lv_label_get_text(label_obj), "second line"); // 无残留

    // UTF-8 文本按字节原样写入 LVGL
    label.SetText("你好，FoxUI");
    EXPECT_EQ(label.Text(), "你好，FoxUI");
    EXPECT_STREQ(lv_label_get_text(label_obj), "你好，FoxUI");

    // 更新为空字符串
    label.SetText("");
    EXPECT_TRUE(label.Text().empty());
    EXPECT_STREQ(lv_label_get_text(label_obj), "");

    EXPECT_EQ(backend_->set_text_count_, 4);
}

// 测试项4：设置有效 Font —— 新字体在 LVGL 对象上生效，FontResource 保持存活
TEST_F(LabelTest, SetValidFontAppliesToLvglObject)
{
    auto font = GetFont(20);
    ASSERT_TRUE(font.has_value());
    auto *native_font = ui::LvglFontAccess::NativeFont(*font);
    ASSERT_NE(native_font, nullptr);
    ASSERT_EQ(font_live_count_, 1);

    ui::Label label(*screen_);
    auto *font_before = StyleFont(label);
    ASSERT_NE(font_before, nullptr);

    label.SetFont(*font);

    EXPECT_EQ(StyleFont(label), native_font);
    EXPECT_NE(StyleFont(label), font_before);
    // 不只是指针换了：真正生效的字体度量也随之变大
    EXPECT_GT(lv_font_get_line_height(StyleFont(label)), lv_font_get_line_height(font_before));
    EXPECT_EQ(backend_->set_font_count_, 1);
    EXPECT_EQ(backend_->last_font_, native_font);

    EXPECT_TRUE(label.Font().Valid());
    EXPECT_EQ(label.Font().Size(), 20);
    EXPECT_EQ(label.Font().Family(), "Material");

    // Label 与外部句柄共同持有 → 字体资源不会被提前释放
    EXPECT_EQ(font_live_count_, 1);
    EXPECT_EQ(font_backend_->create_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 3u); // Screen + Label + FontData 各一份令牌
}

// 测试项5：设置无效 Font —— 抛出异常，字体与资源都不受影响
TEST_F(LabelTest, SetInvalidFontThrows)
{
    ui::Label label(*screen_);
    auto *font_before = StyleFont(label);
    ASSERT_NE(font_before, nullptr);

    ui::Font invalid_font; // 默认构造 → 无效
    ASSERT_FALSE(invalid_font.Valid());

    EXPECT_THROW(label.SetFont(invalid_font), std::invalid_argument);

    EXPECT_EQ(backend_->set_font_count_, 0);
    EXPECT_EQ(StyleFont(label), font_before); // 样式未被改动
    EXPECT_FALSE(label.Font().Valid());
    EXPECT_EQ(font_backend_->create_count_, 0);
    EXPECT_EQ(font_live_count_, 0);
}

// 补充项：Font 有效但来自其它后端（非 LvglFontResource）—— 同样抛异常
TEST_F(LabelTest, SetFontFromForeignBackendThrows)
{
    auto foreign_backend = std::make_shared<ForeignFontBackend>();
    ui::FontManager foreign_manager(foreign_backend, runtime_);
    ASSERT_TRUE(foreign_manager.RegisterFamily(MakeFamily("Other", "/fonts/other.ttf")));

    ui::FontDescriptor descriptor;
    descriptor.family = "Other";
    descriptor.size = 18;
    auto font = foreign_manager.GetFont(descriptor);
    ASSERT_TRUE(font.has_value());
    EXPECT_TRUE(font->Valid());
    EXPECT_EQ(ui::LvglFontAccess::NativeFont(*font), nullptr); // 无 LVGL 原生字体

    ui::Label label(*screen_);
    auto *font_before = StyleFont(label);
    ASSERT_NE(font_before, nullptr);

    EXPECT_THROW(label.SetFont(*font), std::invalid_argument);

    EXPECT_EQ(backend_->set_font_count_, 0);
    EXPECT_EQ(StyleFont(label), font_before);
    EXPECT_FALSE(label.Font().Valid());
}

// 测试项6：Label 更换 Font —— 新字体生效，旧字体在引用消失后正常释放
TEST_F(LabelTest, ChangeFontAppliesNewAndReleasesOld)
{
    auto old_font = GetFont(18);
    auto new_font = GetFont(26);
    ASSERT_TRUE(old_font.has_value());
    ASSERT_TRUE(new_font.has_value());

    auto *old_native = ui::LvglFontAccess::NativeFont(*old_font);
    auto *new_native = ui::LvglFontAccess::NativeFont(*new_font);
    ASSERT_NE(old_native, nullptr);
    ASSERT_NE(new_native, nullptr);
    ASSERT_NE(old_native, new_native);
    EXPECT_GT(lv_font_get_line_height(new_native), lv_font_get_line_height(old_native));

    ui::Label label(*screen_);

    label.SetFont(*old_font);
    EXPECT_EQ(StyleFont(label), old_native);

    label.SetFont(*new_font);
    EXPECT_EQ(StyleFont(label), new_native); // 新字体生效
    EXPECT_EQ(backend_->set_font_count_, 2);
    EXPECT_EQ(label.Font().Size(), 26);

    // 旧字体仍被测试的外部句柄持有，此刻不应释放
    EXPECT_EQ(font_backend_->create_count_, 2);
    EXPECT_EQ(font_live_count_, 2);
    EXPECT_EQ(runtime_->ResourceCount(), 4u); // Screen + Label + 新旧两份 FontData

    old_font.reset(); // 外部句柄释放 → WidgetState 上的旧令牌已被替换，旧字体随之释放
    EXPECT_EQ(font_live_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 3u);
    EXPECT_EQ(StyleFont(label), new_native); // 当前字体不受影响
}

// 测试项7：外部删除 Label（lv_obj_delete）—— Valid() 返回 false，后续操作被拒绝
TEST_F(LabelTest, ExternalDeleteInvalidatesLabel)
{
    auto font = GetFont(20);
    ASSERT_TRUE(font.has_value());

    {
        ui::Label label(*screen_);
        label.SetText("before");
        label.SetFont(*font);
        ASSERT_TRUE(label.Valid());

        auto *label_obj = Native(label);
        ASSERT_NE(label_obj, nullptr);

        lv_obj_delete(label_obj); // 完全绕过 Label wrapper 的外部删除

        EXPECT_FALSE(label.Valid());
        EXPECT_TRUE(screen_->Valid());
        EXPECT_EQ(Native(label), nullptr); // 已销毁对象绝不外泄
        EXPECT_EQ(lv_obj_get_child_count(Native(*screen_)), 0);

        EXPECT_THROW(label.SetText("after"), std::runtime_error);
        EXPECT_THROW(label.SetFont(*font), std::runtime_error);
        EXPECT_EQ(backend_->set_text_count_, 1); // 没有新的原生调用
        EXPECT_EQ(backend_->set_font_count_, 1);

        EXPECT_EQ(backend_->delete_count_, 0); // 外部删除不经过后端
    } // wrapper 析构：不会对已删除的原生对象二次删除

    EXPECT_EQ(backend_->delete_count_, 0); // wrapper 析构没有二次删除原生对象

    // wrapper 已释放它对字体的引用，此刻只剩测试自己的 Font 句柄
    EXPECT_EQ(font_live_count_, 1);
    font.reset();
    EXPECT_EQ(font_live_count_, 0);
}

// 测试项8：Label wrapper 仍存活 —— FontResource 不提前释放
TEST_F(LabelTest, FontResourceNotReleasedWhileLabelWrapperAlive)
{
    {
        auto label = std::make_unique<ui::Label>(*screen_);
        auto font = GetFont(20);
        ASSERT_TRUE(font.has_value());
        auto *native_font = ui::LvglFontAccess::NativeFont(*font);
        ASSERT_NE(native_font, nullptr);

        label->SetFont(*font);
        EXPECT_EQ(StyleFont(*label), native_font);

        font.reset(); // 外部句柄释放，只剩 Label 一侧持有
        EXPECT_EQ(font_live_count_, 1);

        lv_obj_delete(Native(*label)); // 原生对象先被外部删除
        ASSERT_FALSE(label->Valid());

        // wrapper 仍存活：字体资源不得提前释放，Font() 仍可正常读取
        EXPECT_EQ(font_live_count_, 1);
        EXPECT_TRUE(label->Font().Valid());
        EXPECT_EQ(label->Font().Size(), 20);
    } // wrapper 析构 → 资源才释放

    EXPECT_EQ(font_live_count_, 0);
    EXPECT_EQ(backend_->delete_count_, 0);
}

// 测试项9：Label 析构 —— 先删除原生对象，FontResource 最终释放
TEST_F(LabelTest, LabelDestructionReleasesFontResource)
{
    {
        auto label = std::make_unique<ui::Label>(*screen_);
        auto font = GetFont(24);
        ASSERT_TRUE(font.has_value());

        label->SetText("销毁测试");
        label->SetFont(*font);

        font.reset(); // 只由 Label 一侧持有
        EXPECT_EQ(font_live_count_, 1);
    } // Label 析构

    EXPECT_EQ(font_live_count_, 0); // 字体资源最终释放
    EXPECT_EQ(backend_->delete_count_, 1);
    EXPECT_EQ(lv_obj_get_child_count(Native(*screen_)), 0);

    const int delete_index = backend_->IndexOf("delete");
    const int release_index = backend_->IndexOf("release_font");
    ASSERT_GE(delete_index, 0);
    ASSERT_GE(release_index, 0);
    EXPECT_LT(delete_index, release_index); // 原生对象删除先于字体释放
}

// 测试项10：删除父 Container —— Label 失效，字体资源生命周期正确
TEST_F(LabelTest, DeletingParentContainerInvalidatesLabelAndFontLifecycle)
{
    auto container = std::make_unique<ui::Container>(*screen_);
    auto label = std::make_unique<ui::Label>(*container);

    auto font = GetFont(20);
    ASSERT_TRUE(font.has_value());
    auto *native_font = ui::LvglFontAccess::NativeFont(*font);
    ASSERT_NE(native_font, nullptr);

    label->SetText("child");
    label->SetFont(*font);
    EXPECT_EQ(StyleFont(*label), native_font);

    auto *container_obj = Native(*container);
    ASSERT_NE(container_obj, nullptr);
    ASSERT_EQ(lv_obj_get_child_count(container_obj), 1);

    font.reset(); // 字体只由 Label 一侧持有

    container.reset(); // 删除父 Container：一次删除，LVGL 级联删除子对象

    EXPECT_EQ(backend_->delete_count_, 1);
    EXPECT_FALSE(label->Valid()); // 级联删除回调把 Label 置无效
    EXPECT_EQ(Native(*label), nullptr);
    EXPECT_TRUE(screen_->Valid());
    EXPECT_EQ(lv_obj_get_child_count(Native(*screen_)), 0);

    // Label wrapper 仍存活 → 字体资源不提前释放
    EXPECT_EQ(font_live_count_, 1);
    EXPECT_TRUE(label->Font().Valid());
    EXPECT_EQ(label->Font().Size(), 20);

    label.reset(); // wrapper 析构 → 字体资源最终释放，且不重复删除原生对象

    EXPECT_EQ(font_live_count_, 0);
    EXPECT_EQ(backend_->delete_count_, 1);

    const int delete_index = backend_->IndexOf("delete");
    const int release_index = backend_->IndexOf("release_font");
    ASSERT_GE(delete_index, 0);
    ASSERT_GE(release_index, 0);
    EXPECT_LT(delete_index, release_index); // 原生对象删除先于字体释放
}

// 补充项：Label 使用的 Font 占用一份 RuntimeResource，未释放前 Runtime 无法停止
TEST_F(LabelTest, LabelFontBlocksRuntimeUntilLabelReleased)
{
    auto label = std::make_unique<ui::Label>(*screen_);
    auto font = GetFont(20);
    ASSERT_TRUE(font.has_value());

    label->SetFont(*font);
    font.reset(); // 外部句柄释放
    ASSERT_EQ(runtime_->ResourceCount(), 3u); // Screen + Label + FontData 各一份令牌

    runtime_->BeginShutdown();
    EXPECT_FALSE(runtime_->TryStop()); // 字体仍被 Label 使用，不能停止

    label.reset(); // Label 析构 → 字体引用释放 → FontData 令牌归还（ShuttingDown 中允许销毁）

    EXPECT_EQ(font_live_count_, 0);
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // Screen 仍持有一份令牌
    EXPECT_FALSE(runtime_->TryStop());

    screen_.reset(); // Screen 析构 → 最后一份令牌归还
    EXPECT_EQ(runtime_->ResourceCount(), 0u);

    EXPECT_TRUE(runtime_->TryStop());
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Stopped);
}
