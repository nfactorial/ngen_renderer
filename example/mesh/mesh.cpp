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
    using example::Vertex;
    using ngen::renderer::Matrix4;

    constexpr uint32_t kVertexCount = 24;
    constexpr uint32_t kIndexCount = 36;
    constexpr float kHalfExtent = 0.5f;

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

    std::array<float, 3> cross(const std::array<float, 3> &a, const std::array<float, 3> &b)
    {
        return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    }

    // A face's outward normal and its tangent, the direction of +u.
    struct Face
    {
        std::array<float, 3> normal;
        std::array<float, 3> tangent;
    };

    constexpr std::array<Face, 6> kFaces = {{
        {{1, 0, 0}, {0, 0, -1}},
        {{-1, 0, 0}, {0, 0, 1}},
        {{0, 1, 0}, {1, 0, 0}},
        {{0, -1, 0}, {1, 0, 0}},
        {{0, 0, 1}, {1, 0, 0}},
        {{0, 0, -1}, {-1, 0, 0}},
    }};

    constexpr std::array<std::array<float, 2>, 4> kCorners = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};

    // Four vertices per face, at uv (0, 0), (1, 0), (1, 1), (0, 1). The v direction is normal x tangent, so the first
    // triangle (0, 1, 2) runs counter-clockwise seen from outside the cube.
    std::array<Vertex, kVertexCount> makeVertices()
    {
        std::array<Vertex, kVertexCount> vertices{};
        size_t next = 0;
        for (const auto &face : kFaces)
        {
            const auto bitangent = cross(face.normal, face.tangent);
            for (const auto &corner : kCorners)
            {
                Vertex &vertex = vertices[next++];
                for (size_t axis = 0; axis < 3; ++axis)
                {
                    vertex.position[axis] = kHalfExtent * face.normal[axis] +
                                            2 * kHalfExtent * ((corner[0] - 0.5f) * face.tangent[axis] +
                                                               (corner[1] - 0.5f) * bitangent[axis]);
                    vertex.normal[axis] = face.normal[axis];
                    vertex.tangent[axis] = face.tangent[axis];
                }
                vertex.tangent[3] = 1.0f;
                vertex.uv[0] = corner[0];
                vertex.uv[1] = corner[1];
            }
        }
        return vertices;
    }

    std::array<uint32_t, kIndexCount> makeIndices()
    {
        constexpr std::array<uint32_t, 6> kFaceIndices = {0, 1, 2, 0, 2, 3};
        std::array<uint32_t, kIndexCount> indices{};
        for (uint32_t face = 0; face < 6; ++face)
        {
            for (uint32_t i = 0; i < 6; ++i)
            {
                indices[face * 6 + i] = face * 4 + kFaceIndices[i];
            }
        }
        return indices;
    }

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
    ngen::renderer::RendererConfiguration meshRendererConfiguration()
    {
        ngen::renderer::RendererConfiguration configuration;
        for (auto &stage : configuration.stages)
        {
            if (stage.name == "Opaque")
            {
                stage.depth = true;
            }
        }
        return configuration;
    }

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

        const auto vertices = makeVertices();
        auto vertexBuffer = createFilledBuffer(device, BufferUsage::Vertex, std::as_bytes(std::span(vertices)));
        if (!vertexBuffer)
        {
            return std::unexpected(std::move(vertexBuffer.error()));
        }
        vertexBuffer_ = *vertexBuffer;

        const auto indices = makeIndices();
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
        item.indexCount = kIndexCount;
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
