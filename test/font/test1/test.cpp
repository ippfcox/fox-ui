#include <gtest/gtest.h>

#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "ui/font/font_manager.hpp"

#include "core/runtime_resource.hpp"
#include "core/runtime_state.hpp"

namespace
{
    // 通过引用计数追踪 FontResource 的存活数量，用于验证释放时机
    class MockFontResource : public ui::FontResource
    {
    public:
        explicit MockFontResource(int &live_count) : live_count_(live_count)
        {
            ++live_count_;
        }

        ~MockFontResource() override
        {
            --live_count_;
        }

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
            paths_.push_back(path);
            return std::make_unique<MockFontResource>(live_count_);
        }

        int create_count_{0};
        int live_count_{0};
        std::vector<std::string> paths_;
    };

    // Create 返回空：验证创建失败时不会留下 RuntimeResource 令牌
    class FailingFontBackend : public ui::FontBackend
    {
    public:
        std::unique_ptr<ui::FontResource> Create(const std::string &path,
            const ui::FontDescriptor &descriptor) override
        {
            ++create_count_;
            return nullptr;
        }

        int create_count_{0};
    };

    // Create 直接抛异常：验证令牌随局部 RuntimeResource 的 RAII 自动归还
    class ThrowingFontBackend : public ui::FontBackend
    {
    public:
        std::unique_ptr<ui::FontResource> Create(const std::string &path,
            const ui::FontDescriptor &descriptor) override
        {
            ++create_count_;
            throw std::runtime_error("mock font creation failed");
        }

        int create_count_{0};
    };

    // 在另一个线程执行 fn：返回它抛出的异常（没抛出则返回 nullptr）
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

    ui::FontFamily MakeFamily(const std::string &name, const std::string &path)
    {
        ui::FontFamily family;
        family.name = name;
        family.faces.push_back({ui::FontStyle::Normal, path});
        return family;
    }

    ui::FontDescriptor MakeDesc(const std::string &family, int32_t size = 24, int32_t weight = 400)
    {
        ui::FontDescriptor desc;
        desc.family = family;
        desc.size = size;
        desc.weight = weight;
        return desc;
    }
}

class FontManagerTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        backend_ = std::make_shared<MockFontBackend>();

        // FontManager 现在需要 RuntimeState：在测试主线程构造 → 该线程即 UI 线程
        runtime_ = std::make_shared<ui::RuntimeState>();
        manager_ = std::make_unique<ui::FontManager>(backend_, runtime_);
    }

    // runtime_ 先声明 → 后析构，保证 Font 析构时 RuntimeState 仍然有效
    std::shared_ptr<ui::RuntimeState> runtime_;
    std::shared_ptr<MockFontBackend> backend_;
    std::unique_ptr<ui::FontManager> manager_;
};

// 测试项1：注册相同 Family 两次，第二次失败
TEST_F(FontManagerTest, RegisterSameFamilyTwiceFails)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));
    EXPECT_FALSE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/b.ttf")));
}

// 测试项2：请求不存在的 Family，返回空
TEST_F(FontManagerTest, GetFontUnknownFamilyReturnsEmpty)
{
    auto font = manager_->GetFont(MakeDesc("NoSuchFamily"));
    EXPECT_FALSE(font.has_value());
    EXPECT_EQ(backend_->create_count_, 0);
}

// 测试项3：连续请求相同 Descriptor，只创建一次
TEST_F(FontManagerTest, SameDescriptorCreatesOnlyOnce)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto f1 = manager_->GetFont(MakeDesc("Noto"));
    auto f2 = manager_->GetFont(MakeDesc("Noto"));

    ASSERT_TRUE(f1.has_value());
    ASSERT_TRUE(f2.has_value());
    EXPECT_EQ(backend_->create_count_, 1);
}

// 测试项4：请求不同 weight，创建不同实例
TEST_F(FontManagerTest, DifferentWeightCreatesSeparateInstances)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto f1 = manager_->GetFont(MakeDesc("Noto", 24, 400));
    auto f2 = manager_->GetFont(MakeDesc("Noto", 24, 700));

    ASSERT_TRUE(f1.has_value());
    ASSERT_TRUE(f2.has_value());
    EXPECT_EQ(backend_->create_count_, 2);
    EXPECT_EQ(f1->Weight(), 400);
    EXPECT_EQ(f2->Weight(), 700);
}

// 测试项5：复制 Font 句柄，不创建新实例
TEST_F(FontManagerTest, CopyFontHandleDoesNotCreateNewInstance)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto f1 = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(f1.has_value());

    ui::Font copied = *f1; // 复制句柄

    EXPECT_TRUE(copied.Valid());
    EXPECT_EQ(backend_->create_count_, 1);
    EXPECT_EQ(backend_->live_count_, 1);
}

// 测试项6：销毁其中一个 Font，资源仍然有效
TEST_F(FontManagerTest, DestroyingOneFontKeepsResourceValid)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto f1 = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(f1.has_value());
    ui::Font copied = *f1;

    f1 = ui::Font{}; // 销毁其中一个句柄

    EXPECT_TRUE(copied.Valid());
    EXPECT_EQ(copied.Size(), 24);
    EXPECT_EQ(backend_->live_count_, 1);
}

// 测试项7：销毁最后一个 Font，FontData 和 Resource 释放
TEST_F(FontManagerTest, DestroyingLastFontReleasesResource)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    {
        auto f1 = manager_->GetFont(MakeDesc("Noto"));
        ASSERT_TRUE(f1.has_value());
        EXPECT_EQ(backend_->live_count_, 1);
    } // f1 在此析构，manager 内部缓存是 weak_ptr，不延长生命周期

    EXPECT_EQ(backend_->live_count_, 0);
}

// 测试项8：注销 Family 后，已有 Font 仍然有效
TEST_F(FontManagerTest, ExistingFontValidAfterUnregisterFamily)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto f1 = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(f1.has_value());

    EXPECT_TRUE(manager_->UnregisterFamily("Noto"));

    EXPECT_TRUE(f1->Valid());
    EXPECT_EQ(f1->Size(), 24);
    EXPECT_EQ(backend_->live_count_, 1);
}

// 测试项9：注销后重新注册同名 Family，使用新字体路径
TEST_F(FontManagerTest, ReRegisterFamilyUsesNewPath)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto f1 = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(f1.has_value());

    ASSERT_TRUE(manager_->UnregisterFamily("Noto"));
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/b.ttf")));

    auto f2 = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(f2.has_value());

    ASSERT_EQ(backend_->paths_.size(), 2u);
    EXPECT_EQ(backend_->paths_[0], "/fonts/a.ttf");
    EXPECT_EQ(backend_->paths_[1], "/fonts/b.ttf");
}

// ===== RuntimeState 联动（FontManager 现在持有 RuntimeState） =====

// 新增项1：GetFont 会为 FontData 申请一个 RuntimeResource 令牌
TEST_F(FontManagerTest, GetFontAcquiresRuntimeToken)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Running);

    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // FontData 持有一份令牌

    font.reset(); // 最后一个句柄释放 → FontData 析构 → 令牌归还
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项2：复制 Font 句柄共享同一份 FontData，因此只有一份令牌
TEST_F(FontManagerTest, CopiedFontHandlesShareOneRuntimeToken)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());

    ui::Font copied = *font;
    ui::Font again = manager_->GetFont(MakeDesc("Noto")).value(); // 命中缓存，同一 FontData

    EXPECT_EQ(runtime_->ResourceCount(), 1u);
    EXPECT_EQ(backend_->create_count_, 1);

    copied = ui::Font{};
    *font = ui::Font{};

    EXPECT_EQ(runtime_->ResourceCount(), 1u); // 仍由 again 持有的 FontData 存活

    again = ui::Font{};
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项3：Font 存活期间阻止 Runtime 停止，释放后才能停止
TEST_F(FontManagerTest, LiveFontBlocksRuntimeStop)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());

    runtime_->BeginShutdown();
    ASSERT_EQ(runtime_->Phase(), ui::RuntimePhase::ShuttingDown);

    EXPECT_FALSE(runtime_->TryStop()); // 字体资源未清空
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::ShuttingDown);

    font.reset(); // ShuttingDown 中销毁 Font 是允许的
    EXPECT_EQ(backend_->live_count_, 0);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);

    EXPECT_TRUE(runtime_->TryStop());
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Stopped);
}

// 新增项4：Shutdown 后 GetFont 抛异常，且不创建资源、不申请令牌
TEST_F(FontManagerTest, GetFontThrowsAfterShutdown)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    runtime_->BeginShutdown();
    ASSERT_EQ(runtime_->Phase(), ui::RuntimePhase::ShuttingDown);

    EXPECT_THROW(manager_->GetFont(MakeDesc("Noto")), std::logic_error);

    EXPECT_EQ(backend_->create_count_, 0);
    EXPECT_EQ(backend_->live_count_, 0);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项5：Stopped 后 GetFont 同样抛异常
TEST_F(FontManagerTest, GetFontThrowsAfterStopped)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    runtime_->BeginShutdown();
    ASSERT_TRUE(runtime_->TryStop());
    ASSERT_EQ(runtime_->Phase(), ui::RuntimePhase::Stopped);

    EXPECT_THROW(manager_->GetFont(MakeDesc("Noto")), std::logic_error);
    EXPECT_EQ(backend_->create_count_, 0);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项6：非 UI 线程 GetFont —— 抛异常，不创建资源也不申请令牌
TEST_F(FontManagerTest, GetFontThrowsOnNonUiThread)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));
    ASSERT_TRUE(runtime_->IsUIThread());

    std::optional<ui::Font> result;
    auto error = RunOffUiThread([&] { result = manager_->GetFont(MakeDesc("Noto")); });

    ASSERT_NE(error, nullptr);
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

    EXPECT_FALSE(result.has_value());
    EXPECT_EQ(backend_->create_count_, 0);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);

    // 回到 UI 线程仍可正常使用
    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());
    EXPECT_EQ(runtime_->ResourceCount(), 1u);
    font.reset();
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项7：后端创建失败 —— 返回空且不留令牌（令牌随临时对象归还）
TEST_F(FontManagerTest, FailedFontCreateLeavesNoRuntimeToken)
{
    auto failing_backend = std::make_shared<FailingFontBackend>();
    ui::FontManager failing_manager(failing_backend, runtime_);
    ASSERT_TRUE(failing_manager.RegisterFamily(MakeFamily("Noto", "/fonts/broken.ttf")));

    auto font = failing_manager.GetFont(MakeDesc("Noto"));

    EXPECT_FALSE(font.has_value());
    EXPECT_EQ(failing_backend->create_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项8：无效 Descriptor 走的是提前返回路径，不应申请令牌
TEST_F(FontManagerTest, InvalidDescriptorDoesNotAcquireToken)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    EXPECT_FALSE(manager_->GetFont(MakeDesc("")).has_value());           // family 为空
    EXPECT_FALSE(manager_->GetFont(MakeDesc("Noto", 0)).has_value());    // size 非法
    EXPECT_FALSE(manager_->GetFont(MakeDesc("Noto", 24, 0)).has_value()); // weight 非法
    EXPECT_FALSE(manager_->GetFont(MakeDesc("Unknown")).has_value());    // 未注册

    EXPECT_EQ(backend_->create_count_, 0);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项9：Backend 的 Create 抛异常时，已申请的 RuntimeResource 必须随栈展开自动归还
TEST_F(FontManagerTest, BackendExceptionLeavesNoRuntimeToken)
{
    auto throwing_backend = std::make_shared<ThrowingFontBackend>();
    ui::FontManager throwing_manager(throwing_backend, runtime_);

    ASSERT_TRUE(throwing_manager.RegisterFamily(MakeFamily("Noto", "/fonts/error.ttf")));

    EXPECT_THROW(throwing_manager.GetFont(MakeDesc("Noto")), std::runtime_error);

    EXPECT_EQ(throwing_backend->create_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 0u); // 令牌没有泄漏
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Running);

    // 换一个能用的后端，令牌计数不受影响
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));
    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());
    EXPECT_EQ(runtime_->ResourceCount(), 1u);
    font.reset();
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项10：Shutdown 后，即使缓存里已有 FontData，GetFont 也必须拒绝（防止有人把
// CheckCanCreate 挪到缓存查询之后）
TEST_F(FontManagerTest, CachedFontCannotBeRetrievedAfterShutdown)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());
    ASSERT_EQ(backend_->create_count_, 1);
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    runtime_->BeginShutdown();
    ASSERT_EQ(runtime_->Phase(), ui::RuntimePhase::ShuttingDown);

    // 缓存命中路径同样要先过 CheckCanCreate
    EXPECT_THROW(manager_->GetFont(MakeDesc("Noto")), std::logic_error);

    // 不创建新资源，已持有的 Font 仍然有效 → 令牌计数保持 1
    EXPECT_EQ(backend_->create_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 1u);

    // 已有句柄在 ShuttingDown 中依然可以正常使用/销毁
    EXPECT_TRUE(font->Valid());
    font.reset();
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项11：最后一个 Font 句柄释放后弱缓存失效，再次请求应重新创建（且重新申请令牌）
TEST_F(FontManagerTest, ExpiredCacheEntryCreatesFontAgain)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    {
        auto font = manager_->GetFont(MakeDesc("Noto"));
        ASSERT_TRUE(font.has_value());
        EXPECT_EQ(backend_->create_count_, 1);
        EXPECT_EQ(runtime_->ResourceCount(), 1u);
    } // FontData 只剩 FontManager 缓存里的 weak_ptr → 已失效，令牌归还

    EXPECT_EQ(backend_->live_count_, 0);
    EXPECT_EQ(runtime_->ResourceCount(), 0u);

    // 再次请求：弱缓存过期被清除，重新走 Create 路径
    auto font = manager_->GetFont(MakeDesc("Noto"));

    ASSERT_TRUE(font.has_value());
    EXPECT_EQ(backend_->create_count_, 2); // 确实重新创建了，而不是复用缓存
    EXPECT_EQ(backend_->live_count_, 1);
    EXPECT_EQ(runtime_->ResourceCount(), 1u);
}

// ===== FontManager::Shutdown() =====

// 新增项12：Shutdown 清理数据 —— families/cache 被清空，但外部 Font 持有的资源不受影响
TEST_F(FontManagerTest, ShutdownClearsData)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    manager_->Shutdown();

    EXPECT_FALSE(manager_->HasFamily("Noto"));
    EXPECT_FALSE(manager_->GetFont(MakeDesc("Noto")).has_value()); // 返回 nullopt
    EXPECT_EQ(runtime_->ResourceCount(), 1u);                      // 外部 Font 仍持有资源

    font.reset(); // 外部 Font 释放后计数才归零
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项13：Shutdown 幂等 —— 连续调用两次不崩溃、不重复释放资源
TEST_F(FontManagerTest, ShutdownIsIdempotent)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    manager_->Shutdown();
    manager_->Shutdown(); // 第二次是 no-op（若重复释放令牌，ReleaseResource 会直接 terminate）

    EXPECT_FALSE(manager_->HasFamily("Noto"));
    EXPECT_EQ(runtime_->ResourceCount(), 1u); // 资源未被重复释放，仍由外部 Font 持有
    EXPECT_EQ(backend_->live_count_, 1);

    font.reset(); // 令牌恰好归还一次
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
    EXPECT_EQ(backend_->live_count_, 0);
}

// 新增项14：Shutdown 后拒绝注册/注销
TEST_F(FontManagerTest, ShutdownRejectsRegistration)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    manager_->Shutdown();

    EXPECT_FALSE(manager_->RegisterFamily(MakeFamily("Other", "/fonts/b.ttf")));
    EXPECT_FALSE(manager_->UnregisterFamily("Noto"));
    EXPECT_FALSE(manager_->HasFamily("Noto"));
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
}

// 新增项15：外部 Font 生命周期 —— Shutdown 前创建，Shutdown 后仍有效，释放后计数归零
TEST_F(FontManagerTest, ExternalFontOutlivesShutdown)
{
    ASSERT_TRUE(manager_->RegisterFamily(MakeFamily("Noto", "/fonts/a.ttf")));

    auto font = manager_->GetFont(MakeDesc("Noto"));
    ASSERT_TRUE(font.has_value());
    ASSERT_EQ(runtime_->ResourceCount(), 1u);

    manager_->Shutdown();

    // Shutdown() 只清理 FontManager 自身数据，不触碰 RuntimeState 的状态
    EXPECT_TRUE(font->Valid());
    EXPECT_EQ(font->Size(), 24);
    EXPECT_EQ(runtime_->ResourceCount(), 1u);
    EXPECT_EQ(runtime_->Phase(), ui::RuntimePhase::Running);

    font.reset(); // 释放外部 Font → FontData 析构（CheckCanDestroy 通过）→ 令牌归还
    EXPECT_EQ(runtime_->ResourceCount(), 0u);
    EXPECT_EQ(backend_->live_count_, 0);
}
