// Spec: example. Behaviour changes go through it.
#include "mesh.h"

#include "../support/geometry.h"
#include "../support/matrix.h"
#include "../support/projection.h"

#include <mesh_material_layout.h>

#include <ngen/renderer/material_layout.h>
#include <ngen/rhi/descriptions.h>

#include <SDL3/SDL.h>

#include <array>
#include <cstring>
#include <span>
#include <utility>

namespace
{
    using ngen::renderer::Matrix4;

    // Tunables.
    constexpr float kTurnSpeed = 0.6f; // rad/s about Y
    constexpr float kTilt = 0.5f;      // rad about X
    constexpr float kLightIntensity = 3.0f;

    // The bytes of the material's ParameterBlock, checked against the layout ngen_compile_material wrote for it, so
    // changing the block in mesh_material.slang without this struct fails the build.
    struct MeshParameters
    {
        std::array<float, 4> albedoAlpha;        // rgb albedo, a alpha
        std::array<float, 4> roughnessMetalness; // x roughness, y metalness
    };

    NGEN_CHECK_MATERIAL_SIZE(MeshParameters, mesh_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(MeshParameters, albedoAlpha, mesh_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(MeshParameters, roughnessMetalness, mesh_material_layout);

    constexpr MeshParameters kParameters = {{0.8f, 0.35f, 0.2f, 1.0f}, {0.4f, 0.0f, 0.0f, 0.0f}};

    // The camera sits at (0, 0, 3) looking down -Z with +Y up.
    constexpr Matrix4 kView = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3, 1};

    std::vector<std::byte> makeParameters()
    {
        std::vector<std::byte> bytes(sizeof(kParameters));
        std::memcpy(bytes.data(), &kParameters, sizeof(kParameters));
        return bytes;
    }
} // namespace

namespace example
{
    Mesh::Mesh(std::vector<std::byte> materialBytes) : materialBytes_(std::move(materialBytes))
    {
    }

    Mesh::~Mesh()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Mesh::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
    {
        using namespace ngen::rhi;

        device_ = &device;
        renderer_ = &renderer;
        startNs_ = SDL_GetTicksNS();

        const auto opaque = renderer.stage("Opaque");
        if (!opaque)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no Opaque stage"));
        }
        opaque_ = *opaque;

        const auto vertices = cubeVertices();
        auto vertexBuffer = createFilledBuffer(device, BufferUsage::Vertex, std::as_bytes(std::span(vertices)));
        if (!vertexBuffer)
        {
            return std::unexpected(std::move(vertexBuffer.error()));
        }
        vertexBuffer_ = *vertexBuffer;

        const auto indices = cubeIndices();
        auto indexBuffer = createFilledBuffer(device, BufferUsage::Index, std::as_bytes(std::span(indices)));
        if (!indexBuffer)
        {
            return std::unexpected(std::move(indexBuffer.error()));
        }
        indexBuffer_ = *indexBuffer;

        ngen::renderer::MaterialDescription description;
        description.spirv = materialBytes_;
        description.parameters = makeParameters();
        auto material = renderer.materials().create(description);
        if (!material)
        {
            return std::unexpected(std::move(material.error()));
        }
        material_ = *material;

        return sprites_.create(device, renderer);
    }

    void Mesh::draw(ngen::renderer::RenderList &list, const ngen::platform::PixelSize size) const
    {
        list.setCamera(opaque_, {kView, example::makeProjection(size)});

        list.setAmbient({0.05f, 0.05f, 0.05f});
        const uint32_t light = list.addLight(ngen::renderer::DirectionalLight{{-0.4f, -1.0f, -0.6f}, {1, 1, 1}, kLightIntensity});

        const float seconds = static_cast<float>(SDL_GetTicksNS() - startNs_) * 1e-9f;
        ngen::renderer::MeshItem item;
        item.stage = opaque_;
        item.material = material_;
        item.vertexBuffers = {{0, vertexBuffer_}};
        item.indexBuffer = {indexBuffer_, ngen::rhi::IndexType::Uint32};
        item.indexCount = kCubeIndexCount;
        item.world = multiply(rotationX(kTilt), rotationY(kTurnSpeed * seconds));
        item.lights.indices[0] = light;
        item.lights.count = 1;
        list.add(std::move(item));

        sprites_.draw(list, size);
    }

    void Mesh::destroy() noexcept
    {
        // The sprites were created last, so they go first.
        sprites_.destroy();
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        renderer_->materials().destroy(material_);
        device_->destroy(indexBuffer_);
        device_->destroy(vertexBuffer_);
        material_ = {};
        indexBuffer_ = {};
        vertexBuffer_ = {};
        device_ = nullptr;
        renderer_ = nullptr;
    }
} // namespace example
