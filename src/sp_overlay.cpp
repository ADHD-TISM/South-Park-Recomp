// The settings menu over the picture. See sp_overlay.h. RT64 calls these hooks: init and deinit with
// its device, draw on its present thread for each picture, after the game's part of it.
#include "sp_overlay.h"

#include <cstring>
#include <memory>
#include <vector>

#include "render/rt64_descriptor_sets.h"
#include "render/rt64_render_worker.h"
#include "rhi/rt64_render_hooks.h"
#include "rhi/rt64_render_interface_builders.h"
#include "shaders/FullScreenVS.hlsl.spirv.h"
#include "shaders/TextureCopyPS.hlsl.spirv.h"
#ifdef _WIN32
#include "shaders/FullScreenVS.hlsl.dxil.h"
#include "shaders/TextureCopyPS.hlsl.dxil.h"
#endif

#include "sp_menu.h"

namespace {
    using namespace RT64;

    struct Overlay {
        RenderDevice* device = nullptr;
        std::unique_ptr<RenderWorker> uploader;
        std::unique_ptr<RenderPipelineLayout> layout;
        std::unique_ptr<RenderPipeline> pipeline;
        std::unique_ptr<TextureCopyDescriptorSet> set;
        std::unique_ptr<RenderTexture> texture;
        std::unique_ptr<RenderBuffer> upload;
        uint32_t width = 0, height = 0;
        std::vector<uint32_t> pixels;
    };
    std::unique_ptr<Overlay> overlay;

    void init(RenderInterface* rhi, RenderDevice* device) {
        overlay = std::make_unique<Overlay>();
        overlay->device = device;
        overlay->uploader = std::make_unique<RenderWorker>(device, "South Park menu upload", RenderCommandListType::DIRECT);
        const RenderShaderFormat format = rhi->getCapabilities().shaderFormat;
        std::unique_ptr<RenderShader> vertex, pixel;
#ifdef _WIN32
        if (format == RenderShaderFormat::DXIL) {
            vertex = device->createShader(FullScreenVSBlobDXIL, sizeof(FullScreenVSBlobDXIL), "VSMain", format);
            pixel = device->createShader(TextureCopyPSBlobDXIL, sizeof(TextureCopyPSBlobDXIL), "PSMain", format);
        }
        else
#endif
        {
            vertex = device->createShader(FullScreenVSBlobSPIRV, sizeof(FullScreenVSBlobSPIRV), "VSMain", format);
            pixel = device->createShader(TextureCopyPSBlobSPIRV, sizeof(TextureCopyPSBlobSPIRV), "PSMain", format);
        }
        overlay->set = std::make_unique<TextureCopyDescriptorSet>(device);
        RenderPipelineLayoutBuilder builder;
        builder.begin();
        builder.addPushConstant(0, 0, sizeof(float) * 4, RenderShaderStageFlag::PIXEL);
        builder.addDescriptorSet(*overlay->set);
        builder.end();
        overlay->layout = builder.create(device);
        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = overlay->layout.get();
        desc.vertexShader = vertex.get();
        desc.pixelShader = pixel.get();
        desc.renderTargetFormat[0] = RenderFormat::B8G8R8A8_UNORM;   // RT64's swap chain
        desc.renderTargetBlend[0] = RenderBlendDesc::AlphaBlend();
        desc.renderTargetCount = 1;
        overlay->pipeline = device->createGraphicsPipeline(desc);
    }

    void draw(RenderCommandList* list, RenderFramebuffer* target) {
        const uint32_t width = target->getWidth(), height = target->getHeight();
        if (overlay == nullptr || width == 0 || height == 0) {
            return;
        }
        Overlay& o = *overlay;
        const sp::menu::Picture picture = sp::menu::picture(o.pixels, (int)width, (int)height);
        if (picture == sp::menu::Picture::None) {
            return;
        }
        if (picture == sp::menu::Picture::New) {
            // RT64 waits for each picture to finish on the graphics card, so nothing here is in use.
            const uint32_t row = (width + 63) & ~63u;   // D3D12: 256 byte rows
            if (o.texture == nullptr || o.width != width || o.height != height) {
                o.texture = o.device->createTexture(RenderTextureDesc::Texture2D(width, height, 1, RenderFormat::R8G8B8A8_UNORM));
                o.upload = o.device->createBuffer(RenderBufferDesc::UploadBuffer((uint64_t)row * height * 4));
                o.width = width;
                o.height = height;
                o.set->setTexture(o.set->gInput, o.texture.get(), RenderTextureLayout::SHADER_READ);
            }
            auto* to = static_cast<uint32_t*>(o.upload->map());
            for (uint32_t y = 0; y < height; y++) {
                std::memcpy(to + (size_t)y * row, o.pixels.data() + (size_t)y * width, (size_t)width * 4);
            }
            o.upload->unmap();
            // On its own list, done before RT64 sends `list`: a copy in the middle of `list` would split
            // the drawing of the picture in two, and Vulkan then needs a barrier only RT64 can give.
            RenderWorkerExecution execution(o.uploader.get());
            RenderCommandList* copy = o.uploader->commandList.get();
            copy->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(o.texture.get(), RenderTextureLayout::COPY_DEST));
            copy->copyTextureRegion(RenderTextureCopyLocation::Subresource(o.texture.get()),
                RenderTextureCopyLocation::PlacedFootprint(o.upload.get(), RenderFormat::R8G8B8A8_UNORM, width, height, 1, row));
            copy->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(o.texture.get(), RenderTextureLayout::SHADER_READ));
        }
        const float uv[4] = { 0, 0, (float)width, (float)height };   // interop::TextureCopyCB: uvScroll, uvScale
        list->setViewports(RenderViewport(0, 0, (float)width, (float)height));
        list->setScissors(RenderRect(0, 0, (int32_t)width, (int32_t)height));
        list->setGraphicsPipelineLayout(o.layout.get());
        list->setPipeline(o.pipeline.get());
        list->setGraphicsDescriptorSet(o.set->get(), 0);
        list->setGraphicsPushConstants(0, uv);
        list->drawInstanced(3, 1, 0, 0);
    }

    void deinit() {
        overlay.reset();
    }
}

void sp::overlay_attach() {
    RT64::SetRenderHooks(init, draw, deinit);
}
