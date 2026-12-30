// Spec: material-reload. Behaviour changes go through it.
#include "material_compiler.h"

#include <slang-com-ptr.h>
#include <slang.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace ngen::renderer
{
    namespace
    {
        using Slang::ComPtr;

        // ngen's own shaders, compiled from source with every material. The build gives the folders' absolute paths.
        constexpr const char *kMaterialFolder = NGEN_MATERIAL_SHADER_DIRECTORY;
        constexpr const char *kLightingFolder = NGEN_LIGHTING_SHADER_DIRECTORY;
        constexpr const char *kForwardPath = NGEN_MATERIAL_SHADER_DIRECTORY "/forward.slang";

        // The folder a source's relative paths are from, as a layout header gives them. The build gives it.
        constexpr const char *kProjectRoot = NGEN_PROJECT_ROOT_DIRECTORY;

        // The name the material's module is loaded under. Slang refuses a second module of one name, and a material may
        // have the name of one of ngen's modules, so this is a name no module's file has: it is not an identifier, and
        // Windows allows no such file.
        constexpr const char *kMaterialModule = "<material>";

        // The descriptor set of a material's ParameterBlock.
        constexpr size_t kMaterialSet = 2;

        // Slang takes and gives paths as UTF-8, which is not what std::filesystem::path makes of a char string on Windows.
        std::filesystem::path toPath(const std::string_view utf8)
        {
            return {std::u8string(utf8.begin(), utf8.end())};
        }

        std::string toUtf8(const std::filesystem::path &path)
        {
            const std::u8string utf8 = path.generic_u8string();
            return {utf8.begin(), utf8.end()};
        }

        std::string folderOf(const std::string_view utf8)
        {
            return toUtf8(toPath(utf8).parent_path());
        }

        // The path a source's file is read by, whatever the working directory: a relative one is taken from the project's
        // root, and an absolute one, or none, is as it is.
        std::string fromProjectRoot(const std::string_view utf8)
        {
            if (utf8.empty() || toPath(utf8).is_absolute())
            {
                return std::string(utf8);
            }
            return toUtf8((toPath(kProjectRoot) / toPath(utf8)).lexically_normal());
        }

        // What Slang reads files through, so that every path it asks for is known. Slang holds references to it that its
        // owner outlives, so it counts none.
        class RecordingFileSystem final : public ISlangFileSystem
        {
        public:
            RecordingFileSystem() = default;
            RecordingFileSystem(const RecordingFileSystem &) = delete;
            RecordingFileSystem &operator=(const RecordingFileSystem &) = delete;

            // The file's contents, the path being recorded; empty when it cannot be read.
            [[nodiscard]] std::optional<std::string> read(const std::filesystem::path &path)
            {
                std::optional<std::filesystem::file_time_type> time = modificationTime(path);
                std::optional<std::string> contents;
                if (std::ifstream file(path, std::ios::binary); time && file)
                {
                    contents.emplace(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
                }
                else
                {
                    time.reset();
                }
                // The first time stands, so that a file changed between two reads of it counts as changed.
                if (std::ranges::find(files_, path, &SourceFile::path) == files_.end())
                {
                    files_.push_back({path, time});
                }
                return contents;
            }

            // The paths recorded, in the order first asked for.
            [[nodiscard]] std::vector<SourceFile> takeFiles()
            {
                return std::move(files_);
            }

            SLANG_NO_THROW SlangResult SLANG_MCALL loadFile(const char *const path, ISlangBlob **const outBlob) override
            {
                // Slang would use a compiled module without checking that it is current.
                if (std::string_view(path).ends_with(".slang-module"))
                {
                    return SLANG_E_NOT_FOUND;
                }
                std::optional<std::string> contents = read(toPath(path));
                if (!contents)
                {
                    return SLANG_E_NOT_FOUND;
                }
                if (contents->empty())
                {
                    // Slang makes no blob of no bytes, and a blank line says the same.
                    *contents = "\n";
                }
                *outBlob = slang_createBlob(contents->data(), contents->size());
                return *outBlob != nullptr ? SLANG_OK : SLANG_FAIL;
            }

            SLANG_NO_THROW void *SLANG_MCALL castAs(const SlangUUID &guid) override
            {
                const bool provided = guid == ISlangUnknown::getTypeGuid() || guid == ISlangCastable::getTypeGuid() ||
                                      guid == ISlangFileSystem::getTypeGuid();
                return provided ? static_cast<ISlangFileSystem *>(this) : nullptr;
            }

            SLANG_NO_THROW SlangResult SLANG_MCALL queryInterface(const SlangUUID &guid, void **const outObject) override
            {
                *outObject = castAs(guid);
                return *outObject != nullptr ? SLANG_OK : SLANG_E_NO_INTERFACE;
            }

            SLANG_NO_THROW uint32_t SLANG_MCALL addRef() override
            {
                return 1;
            }

            SLANG_NO_THROW uint32_t SLANG_MCALL release() override
            {
                return 1;
            }

        private:
            std::vector<SourceFile> files_;
        };

        // The error of a call to Slang that failed: its diagnostics, or, when it gave none, that `call` failed.
        std::unexpected<ngen::Error> slangFailed(const char *const call, ISlangBlob *const diagnostics)
        {
            if (diagnostics == nullptr || diagnostics->getBufferSize() == 0)
            {
                return std::unexpected(
                    ngen::makeError(ngen::ErrorCode::Internal, std::string("Slang gave no reason for a failed ") + call));
            }
            return std::unexpected(ngen::makeError(
                ngen::ErrorCode::InvalidArgument,
                std::string(static_cast<const char *>(diagnostics->getBufferPointer()), diagnostics->getBufferSize())));
        }

        // The modules of one program and the session that owns them.
        struct LoadedModules
        {
            ComPtr<slang::ISession> session;
            slang::IModule *forward = nullptr;
            slang::IModule *material = nullptr;
        };

        // A session that compiles as ngen_compile_material's link does.
        [[nodiscard]] std::expected<ComPtr<slang::ISession>, ngen::Error> createSession(slang::IGlobalSession &global,
                                                                                        RecordingFileSystem &files,
                                                                                        const MaterialSource &source)
        {
            slang::CompilerOptionEntry entryPointNames;
            entryPointNames.name = slang::CompilerOptionName::VulkanUseEntryPointName;
            entryPointNames.value.intValue0 = 1;

            slang::TargetDesc target;
            target.format = SLANG_SPIRV;
            target.profile = global.findProfile("spirv_1_3");

            const std::string materialFolder = folderOf(fromProjectRoot(source.material));
            const std::string modelFolder = folderOf(fromProjectRoot(source.model));
            std::vector<const char *> importPath{kMaterialFolder, kLightingFolder, materialFolder.c_str()};
            if (!source.model.empty())
            {
                importPath.push_back(modelFolder.c_str());
            }

            slang::SessionDesc description;
            description.targets = &target;
            description.targetCount = 1;
            // slangc's default; the API's is row-major, which would place a block's fields elsewhere than the build does.
            description.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;
            description.searchPaths = importPath.data();
            description.searchPathCount = static_cast<SlangInt>(importPath.size());
            description.fileSystem = &files;
            description.compilerOptionEntries = &entryPointNames;
            description.compilerOptionEntryCount = 1;

            ComPtr<slang::ISession> session;
            if (SLANG_FAILED(global.createSession(description, session.writeRef())))
            {
                return slangFailed("createSession", nullptr);
            }
            return session;
        }

        // Loads forward.slang and the material; the shading model comes with the material's import of it.
        [[nodiscard]] std::expected<LoadedModules, ngen::Error> loadModules(slang::IGlobalSession &global,
                                                                            RecordingFileSystem &files,
                                                                            const MaterialSource &source)
        {
            // Both are read before either is loaded, so that both are recorded whatever fails.
            const std::string materialPath = fromProjectRoot(source.material);
            const std::optional<std::string> material = files.read(toPath(materialPath));
            const std::optional<std::string> forward = files.read(toPath(kForwardPath));
            if (!material || !forward)
            {
                return std::unexpected(
                    ngen::makeError(ngen::ErrorCode::InvalidArgument,
                                    "cannot read '" + std::string(material ? kForwardPath : source.material) + "'"));
            }

            auto session = createSession(global, files, source);
            if (!session)
            {
                return std::unexpected(std::move(session.error()));
            }
            LoadedModules modules;
            modules.session = std::move(*session);

            ComPtr<ISlangBlob> diagnostics;
            modules.forward = modules.session->loadModuleFromSourceString("forward", kForwardPath, forward->c_str(),
                                                                          diagnostics.writeRef());
            if (modules.forward == nullptr)
            {
                return slangFailed("loadModuleFromSourceString", diagnostics);
            }
            modules.material = modules.session->loadModuleFromSourceString(
                kMaterialModule, materialPath.c_str(), material->c_str(), diagnostics.writeRef());
            if (modules.material == nullptr)
            {
                return slangFailed("loadModuleFromSourceString", diagnostics);
            }
            return modules;
        }

        // The modules linked into one program with the two entry points.
        [[nodiscard]] std::expected<ComPtr<slang::IComponentType>, ngen::Error> linkProgram(const LoadedModules &modules)
        {
            ComPtr<ISlangBlob> diagnostics;
            ComPtr<slang::IEntryPoint> vertex;
            if (SLANG_FAILED(modules.forward->findAndCheckEntryPoint("vertexMain", SLANG_STAGE_VERTEX, vertex.writeRef(),
                                                                     diagnostics.writeRef())))
            {
                return slangFailed("findAndCheckEntryPoint of vertexMain", diagnostics);
            }
            ComPtr<slang::IEntryPoint> fragment;
            if (SLANG_FAILED(modules.forward->findAndCheckEntryPoint("fragmentMain", SLANG_STAGE_FRAGMENT,
                                                                     fragment.writeRef(), diagnostics.writeRef())))
            {
                return slangFailed("findAndCheckEntryPoint of fragmentMain", diagnostics);
            }

            const std::array<slang::IComponentType *, 4> parts{modules.forward, modules.material, vertex.get(),
                                                               fragment.get()};
            ComPtr<slang::IComponentType> composite;
            if (SLANG_FAILED(modules.session->createCompositeComponentType(
                    parts.data(), static_cast<SlangInt>(parts.size()), composite.writeRef(), diagnostics.writeRef())))
            {
                return slangFailed("createCompositeComponentType", diagnostics);
            }
            ComPtr<slang::IComponentType> program;
            if (SLANG_FAILED(composite->link(program.writeRef(), diagnostics.writeRef())))
            {
                return slangFailed("link", diagnostics);
            }
            return program;
        }

        // One of ngen's own global parameters. A specialization constant's binding is its id.
        struct EngineParameter
        {
            std::string_view name;
            slang::ParameterCategory category;
            size_t set;
            size_t binding;
        };

        // ngen_renderer's material_reflection_check.cmake lists these too.
        constexpr std::array<EngineParameter, 7> kEngineParameters{{
            {"frame", slang::ParameterCategory::DescriptorTableSlot, 0, 0},
            {"lightPool", slang::ParameterCategory::DescriptorTableSlot, 0, 1},
            {"camera", slang::ParameterCategory::DescriptorTableSlot, 1, 0},
            {"meshConstants", slang::ParameterCategory::PushConstantBuffer, 0, 0},
            {"alphaTest", slang::ParameterCategory::SpecializationConstant, 0, 0},
            {"alphaCutoff", slang::ParameterCategory::SpecializationConstant, 0, 1},
            {"alphaFades", slang::ParameterCategory::SpecializationConstant, 0, 2},
        }};

        // How the parameter is bound: None for one that holds nothing, and Mixed for one bound in several ways.
        slang::ParameterCategory soleCategory(slang::VariableLayoutReflection &parameter)
        {
            switch (parameter.getCategoryCount())
            {
            case 0:
                return slang::ParameterCategory::None;
            case 1:
                return parameter.getCategoryByIndex(0);
            default:
                return slang::ParameterCategory::Mixed;
            }
        }

        bool isEngineParameter(slang::VariableLayoutReflection &parameter)
        {
            const slang::ParameterCategory category = soleCategory(parameter);
            return std::ranges::any_of(kEngineParameters, [&](const EngineParameter &known) {
                return known.name == parameter.getName() && known.category == category &&
                       known.set == parameter.getBindingSpace(category) && known.binding == parameter.getOffset(category);
            });
        }

        bool isMaterialBlock(slang::VariableLayoutReflection &parameter)
        {
            constexpr slang::ParameterCategory set = slang::ParameterCategory::SubElementRegisterSpace;
            return parameter.getTypeLayout()->getKind() == slang::TypeReflection::Kind::ParameterBlock &&
                   soleCategory(parameter) == set && parameter.getOffset(set) == kMaterialSet;
        }

        // A field of a material's block that ngen cannot bind, such as a writable resource.
        struct NotBindable
        {
        };

        using Placement = std::variant<NotBindable, MaterialField, rhi::LayoutBinding>;

        struct BlockField
        {
            std::string_view name; // Slang's
            Placement placement;
        };

        // A material's block as Slang lays it out; without a name when the program has none.
        struct Block
        {
            std::string_view name; // Slang's
            size_t parameterSize = 0;
            std::vector<BlockField> fields; // in declaration order, without those that hold nothing
        };

        // The dimension of a texture shape, or empty for one ngen has none for.
        std::optional<rhi::TextureDimension> textureDimension(const unsigned shape)
        {
            switch (shape)
            {
            case SLANG_TEXTURE_1D:
                return rhi::TextureDimension::Texture1D;
            case SLANG_TEXTURE_1D_ARRAY:
                return rhi::TextureDimension::Texture1DArray;
            case SLANG_TEXTURE_2D:
                return rhi::TextureDimension::Texture2D;
            case SLANG_TEXTURE_2D_ARRAY:
                return rhi::TextureDimension::Texture2DArray;
            case SLANG_TEXTURE_3D:
                return rhi::TextureDimension::Texture3D;
            case SLANG_TEXTURE_CUBE:
                return rhi::TextureDimension::TextureCube;
            case SLANG_TEXTURE_CUBE_ARRAY:
                return rhi::TextureDimension::TextureCubeArray;
            default:
                return std::nullopt;
            }
        }

        // Where a resource field is, judged as ngen_renderer's material_block_check.cmake judges it.
        Placement resourcePlacement(slang::VariableLayoutReflection &field)
        {
            constexpr slang::ParameterCategory slot = slang::ParameterCategory::DescriptorTableSlot;
            if (soleCategory(field) != slot)
            {
                return NotBindable{};
            }

            slang::TypeLayoutReflection *type = field.getTypeLayout();
            size_t count = 1;
            if (type->getKind() == slang::TypeReflection::Kind::Array)
            {
                // 0 for an array with no size, and near the largest there is for one whose size Slang does not know.
                count = type->getElementCount();
                type = type->getElementTypeLayout();
            }
            if (count == 0 || count > std::numeric_limits<uint32_t>::max())
            {
                return NotBindable{};
            }

            rhi::LayoutBinding binding{static_cast<uint32_t>(field.getOffset(slot)), rhi::BindingKind::Sampler,
                                       static_cast<uint32_t>(count)};
            if (type->getKind() == slang::TypeReflection::Kind::SamplerState)
            {
                return binding;
            }
            if (type->getKind() != slang::TypeReflection::Kind::Resource ||
                type->getResourceAccess() != SLANG_RESOURCE_ACCESS_READ)
            {
                return NotBindable{};
            }

            // The build does not tell a texture for comparisons from another.
            const unsigned shape = static_cast<unsigned>(type->getResourceShape()) & ~unsigned{SLANG_TEXTURE_SHADOW_FLAG};
            if (shape == SLANG_STRUCTURED_BUFFER || shape == SLANG_BYTE_ADDRESS_BUFFER)
            {
                binding.kind = rhi::BindingKind::StorageBuffer;
                return binding;
            }
            if (shape == SLANG_TEXTURE_BUFFER)
            {
                binding.kind = rhi::BindingKind::TexelBuffer;
                return binding;
            }
            if (const auto dimension = textureDimension(shape))
            {
                binding.kind = rhi::BindingKind::SampledTexture;
                binding.dimension = *dimension;
                return binding;
            }
            return NotBindable{};
        }

        // Adds the field to the block, unless it holds nothing.
        void readField(Block &block, const std::string_view name, slang::VariableLayoutReflection &field)
        {
            constexpr slang::ParameterCategory value = slang::ParameterCategory::Uniform;
            const slang::ParameterCategory category = soleCategory(field);
            if (category == slang::ParameterCategory::None)
            {
                return;
            }
            if (category == value)
            {
                block.fields.push_back({name, MaterialField{static_cast<uint32_t>(field.getOffset(value)),
                                                            static_cast<uint32_t>(field.getTypeLayout()->getSize(value))}});
                return;
            }
            block.fields.push_back({name, resourcePlacement(field)});
        }

        Block readBlock(slang::VariableLayoutReflection &parameter)
        {
            Block block;
            block.name = parameter.getName();
            slang::TypeLayoutReflection &contents = *parameter.getTypeLayout()->getElementTypeLayout();
            block.parameterSize = contents.getSize(slang::ParameterCategory::Uniform);
            if (contents.getKind() != slang::TypeReflection::Kind::Struct)
            {
                // A block of something other than a struct is one field, named as the block is.
                readField(block, block.name, *parameter.getTypeLayout()->getElementVarLayout());
                return block;
            }
            for (unsigned i = 0; i < contents.getFieldCount(); ++i)
            {
                slang::VariableLayoutReflection &field = *contents.getFieldByIndex(i);
                readField(block, field.getName(), field);
            }
            return block;
        }

        std::unexpected<ngen::Error> layoutChanged(const std::string_view name, const char *const problem)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument,
                                                   "the parameter layout changed: '" + std::string(name) + "' " + problem +
                                                       "; build the game again to use it"));
        }

        // Refuses a block other than the expected one, naming the first difference. Fields added or removed are looked
        // for first, because they move the others.
        [[nodiscard]] std::expected<void, ngen::Error> checkBlock(const Block &block, const MaterialLayout &expected)
        {
            for (const BlockField &field : block.fields)
            {
                if (std::ranges::find(expected.fields, field.name, &NamedMaterialField::name) == expected.fields.end() &&
                    std::ranges::find(expected.resources, field.name, &NamedMaterialResource::name) ==
                        expected.resources.end())
                {
                    return layoutChanged(field.name, "is new");
                }
            }
            const auto isGone = [&block](const std::string_view name) {
                return std::ranges::find(block.fields, name, &BlockField::name) == block.fields.end();
            };
            for (const NamedMaterialField &field : expected.fields)
            {
                if (isGone(field.name))
                {
                    return layoutChanged(field.name, "is gone");
                }
            }
            for (const NamedMaterialResource &resource : expected.resources)
            {
                if (isGone(resource.name))
                {
                    return layoutChanged(resource.name, "is gone");
                }
            }

            // The names are the same, so when every field is the next expected of its kind none is left over.
            size_t values = 0;
            size_t resources = 0;
            for (const BlockField &field : block.fields)
            {
                bool same = false;
                if (const auto *const value = std::get_if<MaterialField>(&field.placement))
                {
                    same = values < expected.fields.size() &&
                           expected.fields[values] == NamedMaterialField{field.name, *value};
                    ++values;
                }
                else if (const auto *const binding = std::get_if<rhi::LayoutBinding>(&field.placement))
                {
                    same = resources < expected.resources.size() &&
                           expected.resources[resources] == NamedMaterialResource{field.name, *binding};
                    ++resources;
                }
                if (!same)
                {
                    return layoutChanged(field.name, "has moved or changed type");
                }
            }
            if (block.parameterSize != expected.parameterSize)
            {
                return layoutChanged(block.name, "has moved or changed type");
            }
            return {};
        }

        // Refuses a program whose global parameters, other than ngen's own, are not the expected block at set 2.
        [[nodiscard]] std::expected<void, ngen::Error> checkLayout(slang::ProgramLayout &program,
                                                                   const MaterialLayout &expected)
        {
            slang::VariableLayoutReflection *materialBlock = nullptr;
            for (unsigned i = 0; i < program.getParameterCount(); ++i)
            {
                slang::VariableLayoutReflection &parameter = *program.getParameterByIndex(i);
                if (isEngineParameter(parameter))
                {
                    continue;
                }
                if (materialBlock != nullptr || !isMaterialBlock(parameter))
                {
                    return layoutChanged(parameter.getName(), "is outside the ParameterBlock at set 2");
                }
                materialBlock = &parameter;
            }
            return checkBlock(materialBlock != nullptr ? readBlock(*materialBlock) : Block{}, expected);
        }

        [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> compileProgram(slang::IGlobalSession &global,
                                                                                        RecordingFileSystem &files,
                                                                                        const MaterialSource &source,
                                                                                        const MaterialLayout &expected)
        {
            const auto modules = loadModules(global, files, source);
            if (!modules)
            {
                return std::unexpected(modules.error());
            }
            const auto program = linkProgram(*modules);
            if (!program)
            {
                return std::unexpected(program.error());
            }

            ComPtr<ISlangBlob> diagnostics;
            slang::ProgramLayout *const layout = (*program)->getLayout(0, diagnostics.writeRef());
            if (layout == nullptr)
            {
                return slangFailed("getLayout", diagnostics);
            }
            if (const auto same = checkLayout(*layout, expected); !same)
            {
                return std::unexpected(same.error());
            }

            ComPtr<ISlangBlob> code;
            if (SLANG_FAILED((*program)->getTargetCode(0, code.writeRef(), diagnostics.writeRef())))
            {
                return slangFailed("getTargetCode", diagnostics);
            }
            const std::span bytes(static_cast<const std::byte *>(code->getBufferPointer()), code->getBufferSize());
            return std::vector<std::byte>(bytes.begin(), bytes.end());
        }
    } // namespace

    std::optional<std::filesystem::file_time_type> modificationTime(const std::filesystem::path &path)
    {
        // An entry, because on Windows it learns all that is asked of it in one call to the system.
        std::error_code error;
        const std::filesystem::directory_entry entry(path, error);
        if (error || !entry.is_regular_file(error))
        {
            return std::nullopt;
        }
        const std::filesystem::file_time_type time = entry.last_write_time(error);
        return error ? std::nullopt : std::optional(time);
    }

    struct MaterialCompiler::Impl
    {
        ComPtr<slang::IGlobalSession> global;
    };

    std::expected<MaterialCompiler, ngen::Error> MaterialCompiler::create()
    {
        auto impl = std::make_unique<Impl>();
        if (SLANG_FAILED(slang::createGlobalSession(impl->global.writeRef())))
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal, "Slang's createGlobalSession failed"));
        }
        return MaterialCompiler(std::move(impl));
    }

    MaterialCompiler::MaterialCompiler(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
    MaterialCompiler::~MaterialCompiler() = default;
    MaterialCompiler::MaterialCompiler(MaterialCompiler &&other) noexcept = default;
    MaterialCompiler &MaterialCompiler::operator=(MaterialCompiler &&other) noexcept = default;

    // The file system is made before, and so outlives, everything compileProgram and loadModules make that holds it.
    Compilation MaterialCompiler::compile(const MaterialSource &source, const MaterialLayout &expected)
    {
        RecordingFileSystem files;
        auto spirv = compileProgram(*impl_->global, files, source, expected);
        return {std::move(spirv), files.takeFiles()};
    }

    Loading MaterialCompiler::load(const MaterialSource &source)
    {
        RecordingFileSystem files;
        std::expected<void, ngen::Error> result;
        if (const auto modules = loadModules(*impl_->global, files, source); !modules)
        {
            result = std::unexpected(modules.error());
        }
        return {std::move(result), files.takeFiles()};
    }
} // namespace ngen::renderer
