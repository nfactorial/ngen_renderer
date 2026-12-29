// Spec: example. Behaviour changes go through it.
// What the frame loop reports of the materials reloaded.
#include "../support/material_reload.h"

#include <ngen/error.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    using ngen::rhi::Severity;
    using Messages = std::vector<std::pair<Severity, std::string>>;

    [[nodiscard]] Messages reported(const std::vector<ngen::renderer::MaterialReload> &reloads)
    {
        Messages messages;
        example::reportReloads(reloads, [&messages](const Severity severity, const std::string_view message)
                               { messages.emplace_back(severity, message); });
        return messages;
    }

    [[nodiscard]] ngen::renderer::MaterialReload failedReload()
    {
        return {"C:/game/broken.slang",
                std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument,
                                                "update: C:/game/broken.slang: line 3: expected ';'"))};
    }
} // namespace

TEST(ReportReloads, AFailedReloadIsOneErrorHoldingItsMessage)
{
    EXPECT_EQ(reported({failedReload()}),
              (Messages{{Severity::Error, "update: C:/game/broken.slang: line 3: expected ';'"}}));
}

TEST(ReportReloads, AGoodReloadIsOneInfoNamingTheMaterial)
{
    EXPECT_EQ(reported({{"C:/game/mesh.slang", {}}}), (Messages{{Severity::Info, "reloaded C:/game/mesh.slang"}}));
}

TEST(ReportReloads, EveryReloadIsReportedInOrder)
{
    EXPECT_EQ(reported({failedReload(), {"C:/game/mesh.slang", {}}}),
              (Messages{{Severity::Error, "update: C:/game/broken.slang: line 3: expected ';'"},
                        {Severity::Info, "reloaded C:/game/mesh.slang"}}));
}

TEST(ReportReloads, NoReloadsSendNothing)
{
    EXPECT_TRUE(reported({}).empty());
}
