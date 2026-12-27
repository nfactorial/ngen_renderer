// Spec: rhi. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace ngen::rhi
{
    // The recorder for one frame's commands. Misuse (a command outside its place, a null or stale handle)
    // skips the command and sends an Error message to the device's sink.
    //
    // The command list tracks the ResourceState of the swap chain image, of its depth image and of each render target
    // texture. The first two are Undefined at beginFrame and a texture is in ShaderRead; each barrier on one leaves it
    // in `after`. endFrame moves the swap chain image from its tracked state to Present, unless it is already there,
    // and each live render target texture not in ShaderRead back to it; it leaves the depth image as it is.
    //
    // A texture's contents are kept from frame to frame, except that a pass whose store is DontCare leaves them
    // undefined. A frame whose endFrame failed may or may not have drawn to it.
    class CommandList
    {
    public:
        virtual ~CommandList() = default;

        // Makes every earlier use of the target in `before` finish before any later use in `after`, and
        // changes its state to `after`. Both ColorAttachment orders one pass's colour writes before the next's.
        // Skipped with an Error message inside beginRendering...endRendering, on a TestImage, on a texture that is stale
        // or no render target, when a texture's format never takes `before` or `after`, or when validate(barrier,
        // trackedState) fails.
        virtual void barrier(const Barrier &barrier) = 0;

        // Starts rendering to the target's texture, or to this frame's swap chain image when that is null, and with
        // `depth` to its texture, or to the swap chain's depth image, too, with the full image as render area; the pass
        // has depth when `depth` is given. An image not in its attachment state is first moved there from its tracked
        // state, as a barrier would: the colour image first, then the depth image. In a GPU backend each pass starts
        // with the full image as viewport and scissor; a setViewport or setScissor lasts until the end of its pass.
        //
        // A pass to a texture of more than one sample draws to its multisampled image, as one to the swap chain does,
        // and when its store is Store also resolves it into the image shaders sample.
        //
        // Skipped, making neither move, with an Error message when depth->clearDepth is not finite or is outside 0 to
        // 1; when a texture is stale, is not a renderTarget, or is a Depth one as colour or a colour one as depth; when
        // one of the two targets is a texture and the other the swap chain's; or when the two textures differ in width,
        // height or sampleCount.
        virtual void beginRendering(const ColorTarget &target, const DepthTarget *depth = nullptr) = 0;
        virtual void endRendering() = 0;

        virtual void setViewport(float x, float y, float width, float height, float minDepth = 0,
                                 float maxDepth = 1) = 0;

        // Skipped with an Error message when x or y is negative, because a GPU scissor's offset is 0 or more.
        virtual void setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height) = 0;

        // bindPipeline, bindVertexBuffer, bindIndexBuffer, bindGroup, pushConstants, draw and drawIndexed are
        // recorded only between beginRendering and endRendering. bindPipeline clears every bound group and the push
        // constants; beginRendering also clears the index buffer.
        //
        // bindPipeline skips a pipeline whose targets do not include the one the pass draws to, with an Error message
        // naming that target, and one that uses depth in a pass without depth, or does not in a pass with depth, with
        // an Error message saying which; the draws that follow are skipped until a matching pipeline is bound.
        virtual void bindPipeline(PipelineHandle pipeline) = 0;
        virtual void bindVertexBuffer(uint32_t binding, BufferHandle buffer, uint64_t offset = 0) = 0;

        // Binds the index buffer for the indexed draws that follow in the pass. Needs a buffer created with
        // BufferUsage::Index, and an offset inside it that is a multiple of the index size.
        virtual void bindIndexBuffer(BufferHandle buffer, IndexType type, uint64_t offset = 0) = 0;

        // Binds the group at the slot for the draws that follow in the pass. Needs a pipeline bound in this pass
        // whose layout at the slot is the group's, and a group none of whose resources has been destroyed and whose
        // render target textures are all in ShaderRead.
        virtual void bindGroup(BindingSlot slot, BindGroupHandle group) = 0;

        // Sets the push constants from offset 0 for the draws that follow in the pass. Needs a pipeline bound in
        // this pass, and exactly its pushConstantSize bytes.
        virtual void pushConstants(std::span<const std::byte> data) = 0;

        // Skipped while a slot whose pipeline layout is non-empty has no group bound in the pass, or while the
        // pipeline has push constants and none were set in the pass since it was bound.
        virtual void draw(uint32_t vertexCount, uint32_t instanceCount = 1, uint32_t firstVertex = 0,
                          uint32_t firstInstance = 0) = 0;

        // Draws indexCount vertices whose numbers are the bound indices from firstIndex, each plus vertexOffset.
        // Skipped as draw is, and while no index buffer is bound in the pass.
        virtual void drawIndexed(uint32_t indexCount, uint32_t instanceCount = 1, uint32_t firstIndex = 0,
                                 int32_t vertexOffset = 0, uint32_t firstInstance = 0) = 0;
    };
} // namespace ngen::rhi
