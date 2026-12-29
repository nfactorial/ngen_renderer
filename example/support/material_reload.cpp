// Spec: example. Behaviour changes go through it.
#include "material_reload.h"

namespace example
{
    void reportReloads(const std::span<const ngen::renderer::MaterialReload> reloads,
                       const ngen::rhi::MessageSink &sink)
    {
        for (const auto &reload : reloads)
        {
            if (reload.result)
            {
                sink(ngen::rhi::Severity::Info, "reloaded " + reload.material);
            }
            else
            {
                sink(ngen::rhi::Severity::Error, reload.result.error().message);
            }
        }
    }
} // namespace example
