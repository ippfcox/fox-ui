#include "font_data.hpp"

namespace ui
{
    FontData::FontData(FontDescriptor descriptor,
        std::shared_ptr<FontBackend> backend,
        std::shared_ptr<RuntimeState> runtime,
        RuntimeResource runtime_resource,
        std::unique_ptr<FontResource> resource)
        : descriptor_(std::move(descriptor)),
          backend_(std::move(backend)),
          runtime_(std::move(runtime)),
          runtime_resource_(std::move(runtime_resource)),
          resource_(std::move(resource))
    {
    }

    FontData::~FontData()
    {
        runtime_->CheckCanDestroy();
        resource_.reset();
        runtime_resource_.Reset();
    }

    const FontDescriptor &FontData::Descriptor() const noexcept
    {
        return descriptor_;
    }

    FontResource *FontData::Resource() const noexcept
    {
        return resource_.get();
    }
}