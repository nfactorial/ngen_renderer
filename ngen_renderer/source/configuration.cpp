// Spec: renderer. Behaviour changes go through it.
#include <ngen/renderer/configuration.h>

#include <span>
#include <unordered_set>

namespace ngen::renderer
{
    namespace
    {
        std::unexpected<ngen::Error> invalid(const std::string &reason)
        {
            return std::unexpected(makeError(ErrorCode::InvalidArgument, "validate: " + reason));
        }

        // There is at least one stage, and stage names are non-empty and unique. `list` is what a message calls the
        // stage list.
        [[nodiscard]] std::expected<void, ngen::Error> validateStages(const std::span<const StageDescription> stages,
                                                                      const std::string &list)
        {
            if (stages.empty())
            {
                return invalid(list + " has no stages");
            }

            std::unordered_set<std::string> seen;
            for (size_t i = 0; i < stages.size(); ++i)
            {
                const std::string &name = stages[i].name;
                if (name.empty())
                {
                    return invalid("stage " + std::to_string(i) + " of " + list + " has an empty name");
                }
                if (!seen.insert(name).second)
                {
                    return invalid("stage \"" + name + "\" of " + list + " is named more than once");
                }
            }
            return {};
        }
    } // namespace

    std::vector<StageDescription> defaultStages()
    {
        return {{"Shadow"}, {"Opaque"}, {"Transparent"}, {"PostProcess"}, {"UI"}};
    }

    std::expected<void, ngen::Error> validate(const RendererConfiguration &configuration)
    {
        if (auto valid = validateStages(configuration.stages, "the main stage list"); !valid)
        {
            return valid;
        }

        std::unordered_set<std::string> seen;
        for (size_t i = 0; i < configuration.textureLists.size(); ++i)
        {
            const TextureStageList &list = configuration.textureLists[i];
            if (list.name.empty())
            {
                return invalid("textureLists[" + std::to_string(i) + "] has an empty name");
            }
            const std::string name = "stage list \"" + list.name + "\"";
            if (!seen.insert(list.name).second)
            {
                return invalid(name + " is named more than once");
            }
            if (list.target.format == rhi::TextureFormat::Depth)
            {
                return invalid(name + " has a target of the format Depth, which is not a colour format");
            }
            if (!rhi::isSampleCount(list.target.sampleCount))
            {
                return invalid(name + " has a target of sampleCount " + std::to_string(list.target.sampleCount) +
                               ", which must be 1, 2, 4 or 8");
            }
            if (auto valid = validateStages(list.stages, name); !valid)
            {
                return valid;
            }
        }

        if (configuration.budget.renderLists == 0)
        {
            return invalid("budget.renderLists is 0, but every frame has the main render list");
        }
        return {};
    }
} // namespace ngen::renderer
