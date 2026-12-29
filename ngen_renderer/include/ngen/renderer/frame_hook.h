// Spec: renderer. Behaviour changes go through it.
#pragma once

namespace ngen::renderer
{
    class MaterialStore;

    // What a renderer calls before each frame, once it is given to Renderer::setFrameHook.
    class FrameHook
    {
    public:
        FrameHook() = default;
        FrameHook(const FrameHook &) = delete;
        FrameHook &operator=(const FrameHook &) = delete;
        virtual ~FrameHook() = default;

        // Called once by every render, whatever that then returns, with the renderer's materials and before it checks
        // anything, so a shader replaced here is the one the frame draws with. It must not call the renderer.
        virtual void beforeFrame(MaterialStore &materials) = 0;
    };
} // namespace ngen::renderer
