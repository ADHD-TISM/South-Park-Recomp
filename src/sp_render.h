#ifndef SP_RENDER_H
#define SP_RENDER_H

#include <atomic>
#include <cstdint>
#include <memory>

#include "common/rt64_user_configuration.h"
#include "ultramodern/renderer_context.hpp"

namespace RT64 {
    struct Application;
}

namespace sp {
    namespace renderer {
        class RT64Context final : public ultramodern::renderer::RendererContext {
        public:
            ~RT64Context() override;
            RT64Context(uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode);

            bool valid() override { return static_cast<bool>(app); }

            bool update_config(const ultramodern::renderer::GraphicsConfig& old_config, const ultramodern::renderer::GraphicsConfig& new_config) override;

            void enable_instant_present() override;
            void send_dl(const OSTask* task) override;
            void send_dummy_workload(uint32_t fb_address) override;
            void update_screen() override;
            void shutdown() override;
            uint32_t get_display_framerate() const override;
            float get_resolution_scale() const override;

        private:
            std::unique_ptr<RT64::Application> app;
            // The config in use: update_config compares with this, not the caller's copy.
            ultramodern::renderer::GraphicsConfig last_applied{};
            bool apply_config(const ultramodern::renderer::GraphicsConfig& old_config, const ultramodern::renderer::GraphicsConfig& new_config);
        };

        // Install the watch on the game's main loop receive that the settings menu's redraw
        // (update_screen) waits for. Call once, before the game starts.
        void watch_main_loop();

        // set_graphics_config with a number: returns it. config_requested() is the newest number,
        // config_applied the number of the config the graphics thread has put in use; every task
        // it takes after that is drawn with it. Lets the menu hold (main.cpp) wait for its scale.
        uint64_t push_graphics_config(const ultramodern::renderer::GraphicsConfig& config);
        uint64_t config_requested();
        extern std::atomic<uint64_t> config_applied;

        std::unique_ptr<ultramodern::renderer::RendererContext> create_render_context(uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode);
    }
}

#endif
