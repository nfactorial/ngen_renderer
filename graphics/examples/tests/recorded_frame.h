// Spec: example. Behaviour changes go through it.
// What the tests of the examples' scenes read of the frames a FakeDevice recorded.
#pragma once

#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <variant>
#include <vector>

namespace example::tests
{
    // What one pass of a recorded frame drew to and drew.
    struct Pass
    {
        ngen::rhi::BeginRenderingCommand begin;
        std::vector<ngen::rhi::PipelineHandle> pipelines;
        std::vector<ngen::rhi::BindGroupHandle> materialGroups;
        std::vector<std::vector<std::byte>> pushConstants;
        std::vector<ngen::rhi::DrawCommand> draws;
        std::vector<uint32_t> indexCounts;
    };

    [[nodiscard]] inline std::vector<Pass> passesOf(const std::vector<ngen::rhi::RecordedCommand> &commands)
    {
        std::vector<Pass> passes;
        for (const ngen::rhi::RecordedCommand &command : commands)
        {
            if (const auto *const begin = std::get_if<ngen::rhi::BeginRenderingCommand>(&command))
            {
                passes.push_back({*begin, {}, {}, {}, {}, {}});
                continue;
            }
            if (passes.empty())
            {
                continue;
            }
            Pass &pass = passes.back();
            if (const auto *const pipeline = std::get_if<ngen::rhi::BindPipelineCommand>(&command))
            {
                pass.pipelines.push_back(pipeline->pipeline);
            }
            else if (const auto *const group = std::get_if<ngen::rhi::BindGroupCommand>(&command))
            {
                if (group->slot == ngen::rhi::BindingSlot::Material)
                {
                    pass.materialGroups.push_back(group->group);
                }
            }
            else if (const auto *const pushed = std::get_if<ngen::rhi::PushConstantsCommand>(&command))
            {
                pass.pushConstants.push_back(pushed->data);
            }
            else if (const auto *const draw = std::get_if<ngen::rhi::DrawCommand>(&command))
            {
                pass.draws.push_back(*draw);
            }
            else if (const auto *const indexed = std::get_if<ngen::rhi::DrawIndexedCommand>(&command))
            {
                pass.indexCounts.push_back(indexed->indexCount);
            }
        }
        return passes;
    }

    [[nodiscard]] inline std::array<float, 4> floatsOf(const std::vector<std::byte> &bytes)
    {
        std::array<float, 4> values{};
        EXPECT_EQ(bytes.size(), sizeof(values));
        std::memcpy(values.data(), bytes.data(), std::min(bytes.size(), sizeof(values)));
        return values;
    }

    // The handles' slots, in order. The fake device gives a destroyed handle's slot to the next one created, so a set
    // takes the slots of the set it replaces only when that one was destroyed before it was made.
    template <typename Handle> [[nodiscard]] std::vector<uint32_t> sortedSlots(const std::span<const Handle> handles)
    {
        std::vector<uint32_t> slots;
        for (const Handle &handle : handles)
        {
            slots.push_back(handle.index);
        }
        std::ranges::sort(slots);
        return slots;
    }
} // namespace example::tests
