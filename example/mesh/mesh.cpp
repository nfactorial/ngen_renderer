// Spec: example. Behaviour changes go through it.
#include "mesh.h"

#include <ngen/rhi/descriptions.h>

#include <SDL3/SDL.h>

#include <array>
#include <cmath>
#include <cstring>
#include <span>
#include <utility>

namespace
{
    using ngen::renderer::Matrix4;

    // The materials' vertex layout: position, normal, tangent (w = 1) and uv, stride 48.
    struct Vertex
    {
        float position[3];
        float normal[3];
        float tangent[4];
        float uv[2];
    };

    static_assert(sizeof(Vertex) == 48);

    constexpr uint32_t kVertexCount = 24;
    constexpr uint32_t kIndexCount = 36;
    constexpr float kHalfExtent = 0.5f;

    // Tunables.
    constexpr float kTurnSpeed = 0.6f; // rad/s about Y
    constexpr float kTilt = 0.5f;      // rad about X
    constexpr std::array<float, 4> kAlbedoAlpha = {0.8f, 0.35f, 0.2f, 1.0f};
    constexpr std::array<float, 4> kRoughnessMetalness = {0.4f, 0.0f, 0.0f, 0.0f};
    constexpr float kLightIntensity = 3.0f;

    constexpr float kFieldOfView = 60.0f * 3.14159265358979f / 180.0f;
    constexpr float kNear = 0.1f;
    constexpr float kFar = 100.0f;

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

    // Column-major: the element in row r, column c is at c * 4 + r.
    Matrix4 multiply(const Matrix4 &a, const Matrix4 &b)
    {
        Matrix4 result{};
        for (size_t column = 0; column < 4; ++column)
        {
            for (size_t row = 0; row < 4; ++row)
            {
                float sum = 0;
                for (size_t k = 0; k < 4; ++k)
                {
                    sum += a[k * 4 + row] * b[column * 4 + k];
                }
                result[column * 4 + row] = sum;
            }
        }
        return result;
    }

    Matrix4 rotationX(const float angle)
    {
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        return {1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1};
    }

    Matrix4 rotationY(const float angle)
    {
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
    }

    // The camera sits at (0, 0, 3) looking down -Z with +Y up.
    constexpr Matrix4 kView = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3, 1};

    // Vulkan's clip space with reversed-Z: depth 1 at view depth -near, 0 at -far, and -f at element 5 so +Y is up on
    // screen (clip y points down); the cube's winding is correct only together with it.
    Matrix4 makeProjection(const float aspect)
    {
        const float f = 1.0f / std::tan(kFieldOfView / 2);
        Matrix4 projection{};
        projection[0] = f / aspect;
        projection[5] = -f;
        projection[10] = kNear / (kFar - kNear);
        projection[11] = -1;
        projection[14] = kNear * kFar / (kFar - kNear);
        return projection;
    }

    std::vector<std::byte> makeParameters()
    {
        std::vector<std::byte> bytes(2 * sizeof(kAlbedoAlpha));
        std::memcpy(bytes.data(), kAlbedoAlpha.data(), sizeof(kAlbedoAlpha));
        std::memcpy(bytes.data() + sizeof(kAlbedoAlpha), kRoughnessMetalness.data(), sizeof(kRoughnessMetalness));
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
        auto vertexBuffer = device.createBuffer({sizeof(vertices), BufferUsage::Vertex});
        if (!vertexBuffer)
        {
            return std::unexpected(std::move(vertexBuffer.error()));
        }
        vertexBuffer_ = *vertexBuffer;
        if (auto written = device.writeBuffer(vertexBuffer_, 0, std::as_bytes(std::span(vertices))); !written)
        {
            return std::unexpected(std::move(written.error()));
        }

        const auto indices = makeIndices();
        auto indexBuffer = device.createBuffer({sizeof(indices), BufferUsage::Index});
        if (!indexBuffer)
        {
            return std::unexpected(std::move(indexBuffer.error()));
        }
        indexBuffer_ = *indexBuffer;
        if (auto written = device.writeBuffer(indexBuffer_, 0, std::as_bytes(std::span(indices))); !written)
        {
            return std::unexpected(std::move(written.error()));
        }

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

    void Mesh::draw(ngen::renderer::RenderList &list) const
    {
        const auto size = device_->swapChainWindowSize();
        const float aspect = size.width == 0 || size.height == 0
                                 ? 1.0f
                                 : static_cast<float>(size.width) / static_cast<float>(size.height);
        list.setCamera(opaque_, {kView, makeProjection(aspect)});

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

        sprites_.draw(list);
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
