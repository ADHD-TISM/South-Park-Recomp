// RT64 glue for South Park. Adapted from Zelda64Recomp's rt64_render_context.cpp
// (texture pack and UI hooks removed).
#include <chrono>
#include <thread>
#include <memory>
#include <cstring>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#define HLSL_CPU
#include "hle/rt64_application.h"

#include "ultramodern/ultramodern.hpp"
#include "ultramodern/config.hpp"
#include "librecomp/game.hpp"

#include "sp_render.h"
#include "sp_game.h"
#include "sp_menu.h"

extern "C" void sp_debug3(const char* label, uint32_t a, uint32_t b, uint32_t c);
// Set while the settings menu holds the game (events.cpp in ultramodern).
extern std::atomic_bool ultramodern_hold_retrace;

// The last display list task, kept to draw the frame again while the game is held.
static OSTask last_task{};
static bool have_last_task = false;
// Screen updates since the last display list arrived. The held game still finishes the frame
// it was building, so the redraw waits until no list has come for a few retraces. (Pacing
// only: what keeps the game out of the list's memory is the main loop watch below.)
static int updates_since_list = 0;

// The menu replay (update_screen) reads and writes live RDRAM: the last display list and the
// memory it points to. The game writes that memory on its main loop thread (func_00207044),
// which acts on each message from queue 0x800CD398 (1 retrace, 2 frame done: the frame done
// handler rebuilds the dynamic buffers). A replay starts only while that thread waits in its
// receive, and the thread cannot leave the receive until the replay and its present are done
// (recomp::set_recv_watch, runtime patch). The settings menu's hold does not decide this: a
// retrace let through just before the hold, or a frame done message, still wakes the loop.
namespace {
    constexpr int32_t main_loop_queue = (int32_t)sp::ram::main_loop_queue;
    std::mutex main_loop_mutex;
    bool main_loop_waiting = false; // under main_loop_mutex
    bool replaying = false;         // under main_loop_mutex

    void main_loop_before_receive() {
        std::lock_guard lock{ main_loop_mutex };
        main_loop_waiting = true;
    }

    // False while a replay runs: the runtime then yields the main loop 1 ms and asks again, as
    // if the loop were busy: external messages still arrive, and game threads of a higher
    // priority still run. Not a native wait, which would stop the whole cooperative game if
    // the renderer stalled mid-replay. Assumes the main loop is the only thread that receives
    // from this queue (func_0020957C also does, but nothing calls it).
    bool main_loop_may_go_on() {
        std::lock_guard lock{ main_loop_mutex };
        if (replaying) {
            return false;
        }
        main_loop_waiting = false;
        return true;
    }
}

void sp::renderer::watch_main_loop() {
    recomp::set_recv_watch(main_loop_queue, main_loop_before_receive, main_loop_may_go_on);
}
// The colour image (frame buffer) the last display list drew into.
static uint32_t debug_last_cimg = 0; // SP_MENU_DEBUG only

static RT64::UserConfiguration::Antialiasing device_max_msaa = RT64::UserConfiguration::Antialiasing::None;
static bool sample_positions_supported = false;
static RT64::RenderSampleCounts device_msaa_counts = RT64::RenderSampleCount::COUNT_1;
static bool high_precision_fb_enabled = false;

static uint8_t DMEM[0x1000];
static uint8_t IMEM[0x1000];

unsigned int MI_INTR_REG = 0;

unsigned int DPC_START_REG = 0;
unsigned int DPC_END_REG = 0;
unsigned int DPC_CURRENT_REG = 0;
unsigned int DPC_STATUS_REG = 0;
unsigned int DPC_CLOCK_REG = 0;
unsigned int DPC_BUFBUSY_REG = 0;
unsigned int DPC_PIPEBUSY_REG = 0;
unsigned int DPC_TMEM_REG = 0;

void dummy_check_interrupts() {}

RT64::UserConfiguration::Antialiasing compute_max_supported_aa(RT64::RenderSampleCounts bits) {
    if (bits & RT64::RenderSampleCount::Bits::COUNT_2) {
        if (bits & RT64::RenderSampleCount::Bits::COUNT_4) {
            if (bits & RT64::RenderSampleCount::Bits::COUNT_8) {
                return RT64::UserConfiguration::Antialiasing::MSAA8X;
            }
            return RT64::UserConfiguration::Antialiasing::MSAA4X;
        }
        return RT64::UserConfiguration::Antialiasing::MSAA2X;
    };
    return RT64::UserConfiguration::Antialiasing::None;
}

RT64::UserConfiguration::AspectRatio to_rt64(ultramodern::renderer::AspectRatio option) {
    switch (option) {
        case ultramodern::renderer::AspectRatio::Original:
            return RT64::UserConfiguration::AspectRatio::Original;
        case ultramodern::renderer::AspectRatio::Expand:
            return RT64::UserConfiguration::AspectRatio::Expand;
        case ultramodern::renderer::AspectRatio::Manual:
            return RT64::UserConfiguration::AspectRatio::Manual;
        case ultramodern::renderer::AspectRatio::OptionCount:
            return RT64::UserConfiguration::AspectRatio::OptionCount;
    }
}

RT64::UserConfiguration::Antialiasing to_rt64(ultramodern::renderer::Antialiasing option) {
    switch (option) {
        case ultramodern::renderer::Antialiasing::None:
            return RT64::UserConfiguration::Antialiasing::None;
        case ultramodern::renderer::Antialiasing::MSAA2X:
            return RT64::UserConfiguration::Antialiasing::MSAA2X;
        case ultramodern::renderer::Antialiasing::MSAA4X:
            return RT64::UserConfiguration::Antialiasing::MSAA4X;
        case ultramodern::renderer::Antialiasing::MSAA8X:
            return RT64::UserConfiguration::Antialiasing::MSAA8X;
        case ultramodern::renderer::Antialiasing::OptionCount:
            return RT64::UserConfiguration::Antialiasing::OptionCount;
    }
}

RT64::UserConfiguration::RefreshRate to_rt64(ultramodern::renderer::RefreshRate option) {
    switch (option) {
        case ultramodern::renderer::RefreshRate::Original:
            return RT64::UserConfiguration::RefreshRate::Original;
        case ultramodern::renderer::RefreshRate::Display:
            return RT64::UserConfiguration::RefreshRate::Display;
        case ultramodern::renderer::RefreshRate::Manual:
            return RT64::UserConfiguration::RefreshRate::Manual;
        case ultramodern::renderer::RefreshRate::OptionCount:
            return RT64::UserConfiguration::RefreshRate::OptionCount;
    }
}

RT64::UserConfiguration::InternalColorFormat to_rt64(ultramodern::renderer::HighPrecisionFramebuffer option) {
    switch (option) {
        case ultramodern::renderer::HighPrecisionFramebuffer::Off:
            return RT64::UserConfiguration::InternalColorFormat::Standard;
        case ultramodern::renderer::HighPrecisionFramebuffer::On:
            return RT64::UserConfiguration::InternalColorFormat::High;
        case ultramodern::renderer::HighPrecisionFramebuffer::Auto:
            return RT64::UserConfiguration::InternalColorFormat::Automatic;
        case ultramodern::renderer::HighPrecisionFramebuffer::OptionCount:
            return RT64::UserConfiguration::InternalColorFormat::OptionCount;
    }
}

// GraphicsConfig::filter_option: 0 nearest, 1 bilinear, 3 FSR 1, anything else sharp (RT64's pixel scaling).
RT64::UserConfiguration::Filtering to_rt64_filtering(int filter_option) {
    return filter_option == 0 ? RT64::UserConfiguration::Filtering::Nearest :
        filter_option == 1 ? RT64::UserConfiguration::Filtering::Linear :
        filter_option == 3 ? RT64::UserConfiguration::Filtering::FsrEasu : RT64::UserConfiguration::Filtering::AntiAliasedPixelScaling;
}

// The render scale and MSAA in userConfig, lowered if their render targets would not fit in the
// card's video memory: RT64 does not survive a render target it cannot make (it draws with a null
// texture), so a setting over the limit is never sent. Target size as RT64 sets it
// (rt64_workload_queue.cpp, resolutionScale): 240 lines times the scale high, 320 times the scale
// times the widescreen factor wide (window shape / 4:3, with widescreen on). Per pixel: 4 colour targets
// (the game's 3 frame buffers and one more) of 8 bytes (16-bit float RGBA) and a depth target of 4,
// each per sample, plus a resolved copy of each colour target with MSAA. The targets may use half
// the video memory (the rest is for textures, buffers and other programs). Not checked below 1 GB:
// integrated graphics report a small "dedicated" part but draw in system memory. MSAA is lowered
// first, then the scale. Returns what was changed, for the log; empty if nothing. Runs at start,
// at every settings change (update_config) and when the window's size changes (update_screen).
// shortcut: the number of targets is an estimate, not RT64's real count (frame interpolation adds
// targets); a target RT64 still cannot make is not recovered from (that needs RT64 changes).
static std::string fit_render_memory(RT64::Application* app) {
    // Test aid: SP_VRAM_MB=n plays a card with n MB of video memory (read at settings changes only).
    static const char* const vram_test = std::getenv("SP_VRAM_MB");
    const uint64_t vram = vram_test != nullptr ? uint64_t(std::atoll(vram_test)) << 20 : app->device->getDescription().dedicatedVideoMemory;
    if (vram < (uint64_t(1) << 30)) {
        return {};
    }
    RT64::UserConfiguration& config = app->userConfig;
    uint32_t swap_width = 0, swap_height = 0;
    {
        std::scoped_lock<std::mutex> lock(app->sharedQueueResources->configurationMutex);
        swap_width = app->sharedQueueResources->swapChainWidth;
        swap_height = app->sharedQueueResources->swapChainHeight;
    }
    const double wide = config.aspectRatio == RT64::UserConfiguration::AspectRatio::Expand && swap_width > 0 && swap_height > 0
        ? std::max(1.0, (double(swap_width) / swap_height) / (4.0 / 3.0)) : 1.0;
    auto scale = [&]() {
        if (config.resolution == RT64::UserConfiguration::Resolution::WindowIntegerScale) {
            return swap_height > 0 ? double((swap_height + 239) / 240) : 1.0;
        }
        return config.resolutionMultiplier;
    };
    auto need = [&]() {
        const uint64_t pixels = uint64_t(320 * scale() * wide) * uint64_t(240 * scale());
        const uint64_t samples = config.msaaSampleCount();
        return pixels * (samples * (4 * 8 + 4) + (samples > 1 ? 4 * 8 : 0));
    };
    const uint64_t budget = vram / 2;
    if (need() <= budget) {
        return {};
    }
    const double asked_scale = scale();
    const uint32_t asked_samples = config.msaaSampleCount();
    const uint64_t asked_need = need();
    using AA = RT64::UserConfiguration::Antialiasing;
    while (need() > budget) {
        if (config.antialiasing != AA::None) {
            config.antialiasing = config.antialiasing == AA::MSAA8X ? AA::MSAA4X : config.antialiasing == AA::MSAA4X ? AA::MSAA2X : AA::None;
        }
        else if (scale() > 1.0) {
            const double lower = std::max(1.0, std::floor(scale() / 2.0));
            config.resolution = RT64::UserConfiguration::Resolution::Manual;
            config.resolutionMultiplier = lower;
        }
        else {
            break;
        }
    }
    char text[240];
    std::snprintf(text, sizeof text, "%gx with %ux MSAA needs about %llu MB of graphics memory, over the %llu MB "
        "allowed on this card (%llu MB): drawing at %gx with %ux MSAA", asked_scale, asked_samples,
        (unsigned long long)(asked_need >> 20), (unsigned long long)(budget >> 20), (unsigned long long)(vram >> 20),
        scale(), config.msaaSampleCount());
    return text;
}

namespace {
    std::mutex config_mutex;          // pairs each config with its number
    uint64_t config_number = 0;       // under config_mutex
}
std::atomic<uint64_t> sp::renderer::config_applied{ 0 };

uint64_t sp::renderer::push_graphics_config(const ultramodern::renderer::GraphicsConfig& config) {
    std::lock_guard lock{ config_mutex };
    ultramodern::renderer::set_graphics_config(config);
    return ++config_number;
}

uint64_t sp::renderer::config_requested() {
    std::lock_guard lock{ config_mutex };
    return config_number;
}

void set_application_user_config(RT64::Application* application, const ultramodern::renderer::GraphicsConfig& config) {
    switch (config.res_option) {
        default:
        case ultramodern::renderer::Resolution::Auto:
            application->userConfig.resolution = RT64::UserConfiguration::Resolution::WindowIntegerScale;
            application->userConfig.downsampleMultiplier = 1;
            break;
        // In this port ds_option is the fixed render scale (1, 2, 4 or 8; see make_graphics_config),
        // not a downsample factor: the picture is drawn at that scale and never downsampled.
        case ultramodern::renderer::Resolution::Original:
            application->userConfig.resolution = RT64::UserConfiguration::Resolution::Manual;
            application->userConfig.resolutionMultiplier = std::clamp(config.ds_option, 1, 8);
            application->userConfig.downsampleMultiplier = 1;
            break;
        // Not sent by this port since 7e1f62d (make_graphics_config sends every fixed scale as
        // Original with ds_option); kept so the enum stays covered. Do not route 2x here again.
        case ultramodern::renderer::Resolution::Original2x:
            application->userConfig.resolution = RT64::UserConfiguration::Resolution::Manual;
            application->userConfig.resolutionMultiplier = 2.0;
            application->userConfig.downsampleMultiplier = 1;
            break;
    }

    switch (config.hr_option) {
        default:
        case ultramodern::renderer::HUDRatioMode::Original:
            application->userConfig.extAspectRatio = RT64::UserConfiguration::AspectRatio::Original;
            break;
        case ultramodern::renderer::HUDRatioMode::Clamp16x9:
            application->userConfig.extAspectRatio = RT64::UserConfiguration::AspectRatio::Manual;
            application->userConfig.extAspectTarget = 16.0/9.0;
            break;
        case ultramodern::renderer::HUDRatioMode::Full:
            application->userConfig.extAspectRatio = RT64::UserConfiguration::AspectRatio::Expand;
            break;
    }

    application->userConfig.filtering = to_rt64_filtering(config.filter_option);
    application->userConfig.fxaa = config.fxaa_option != 0;
    application->userConfig.aspectRatio = to_rt64(config.ar_option);
    application->userConfig.antialiasing = to_rt64(config.msaa_option);
    application->userConfig.refreshRate = to_rt64(config.rr_option);
    application->userConfig.refreshRateTarget = config.rr_manual_value;
    application->userConfig.internalColorFormat = to_rt64(config.hpfb_option);
    application->userConfig.displayBuffering = RT64::UserConfiguration::DisplayBuffering::Triple;
}

// The window's size changed (a drag, fullscreen, another monitor): "Match window" and widescreen
// targets follow it, so the memory check runs again from the player's settings, and a lowered
// scale comes back when the window gets smaller. Graphics thread (update_screen).
static void recheck_render_memory(RT64::Application* app) {
    static uint32_t checked_width = 0, checked_height = 0;
    uint32_t width = 0, height = 0;
    {
        std::scoped_lock<std::mutex> lock(app->sharedQueueResources->configurationMutex);
        width = app->sharedQueueResources->swapChainWidth;
        height = app->sharedQueueResources->swapChainHeight;
    }
    if (width == checked_width && height == checked_height) {
        return;
    }
    checked_width = width;
    checked_height = height;
    const ultramodern::renderer::GraphicsConfig config = ultramodern::renderer::get_graphics_config();
    if (config.res_option != ultramodern::renderer::Resolution::Auto && config.ar_option != ultramodern::renderer::AspectRatio::Expand) {
        return;   // the targets do not depend on the window's size
    }
    RT64::UserConfiguration& user = app->userConfig;
    const auto resolution = user.resolution;
    const double multiplier = user.resolutionMultiplier;
    const auto antialiasing = user.antialiasing;
    set_application_user_config(app, config);
    if ((device_msaa_counts & RT64::UserConfiguration::msaaSampleCount(user.antialiasing)) == 0) {
        user.antialiasing = RT64::UserConfiguration::Antialiasing::None;
    }
    const std::string lowered = fit_render_memory(app);
    if (user.resolution == resolution && user.resolutionMultiplier == multiplier && user.antialiasing == antialiasing) {
        return;
    }
    fprintf(stderr, "[sp] window %ux%u: %s\n", width, height, lowered.empty() ? "render scale and MSAA as set again" : lowered.c_str());
    app->updateUserConfig(true);
    if (user.antialiasing != antialiasing) {
        app->updateMultisampling();
    }
}

ultramodern::renderer::SetupResult map_setup_result(RT64::Application::SetupResult rt64_result) {
    switch (rt64_result) {
        case RT64::Application::SetupResult::Success:
            return ultramodern::renderer::SetupResult::Success;
        case RT64::Application::SetupResult::DynamicLibrariesNotFound:
            return ultramodern::renderer::SetupResult::DynamicLibrariesNotFound;
        case RT64::Application::SetupResult::InvalidGraphicsAPI:
            return ultramodern::renderer::SetupResult::InvalidGraphicsAPI;
        case RT64::Application::SetupResult::GraphicsAPINotFound:
            return ultramodern::renderer::SetupResult::GraphicsAPINotFound;
        case RT64::Application::SetupResult::GraphicsDeviceNotFound:
            return ultramodern::renderer::SetupResult::GraphicsDeviceNotFound;
    }

    fprintf(stderr, "Unhandled `RT64::Application::SetupResult` ?\n");
    assert(false);
    std::exit(EXIT_FAILURE);
}

ultramodern::renderer::GraphicsApi map_graphics_api(RT64::UserConfiguration::GraphicsAPI api) {
    switch (api) {
        case RT64::UserConfiguration::GraphicsAPI::D3D12:
            return ultramodern::renderer::GraphicsApi::D3D12;
        case RT64::UserConfiguration::GraphicsAPI::Vulkan:
            return ultramodern::renderer::GraphicsApi::Vulkan;
        case RT64::UserConfiguration::GraphicsAPI::Metal:
            return ultramodern::renderer::GraphicsApi::Metal;
        case RT64::UserConfiguration::GraphicsAPI::Automatic:
            return ultramodern::renderer::GraphicsApi::Auto;
    }

    fprintf(stderr, "Unhandled `RT64::UserConfiguration::GraphicsAPI` ?\n");
    assert(false);
    std::exit(EXIT_FAILURE);
}

sp::renderer::RT64Context::RT64Context(uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool debug) {
    static unsigned char dummy_rom_header[0x40];

    // Set up the RT64 application core fields.
    RT64::Application::Core appCore{};
#if defined(_WIN32)
    appCore.window = window_handle.window;
#elif defined(__linux__) || defined(__ANDROID__)
    appCore.window = window_handle;
#elif defined(__APPLE__)
    appCore.window.window = window_handle.window;
    appCore.window.view = window_handle.view;
#endif

    appCore.checkInterrupts = dummy_check_interrupts;

    appCore.HEADER = dummy_rom_header;
    appCore.RDRAM = rdram;
    appCore.DMEM = DMEM;
    appCore.IMEM = IMEM;

    appCore.MI_INTR_REG = &MI_INTR_REG;

    appCore.DPC_START_REG = &DPC_START_REG;
    appCore.DPC_END_REG = &DPC_END_REG;
    appCore.DPC_CURRENT_REG = &DPC_CURRENT_REG;
    appCore.DPC_STATUS_REG = &DPC_STATUS_REG;
    appCore.DPC_CLOCK_REG = &DPC_CLOCK_REG;
    appCore.DPC_BUFBUSY_REG = &DPC_BUFBUSY_REG;
    appCore.DPC_PIPEBUSY_REG = &DPC_PIPEBUSY_REG;
    appCore.DPC_TMEM_REG = &DPC_TMEM_REG;

    ultramodern::renderer::ViRegs* vi_regs = ultramodern::renderer::get_vi_regs();

    appCore.VI_STATUS_REG = &vi_regs->VI_STATUS_REG;
    appCore.VI_ORIGIN_REG = &vi_regs->VI_ORIGIN_REG;
    appCore.VI_WIDTH_REG = &vi_regs->VI_WIDTH_REG;
    appCore.VI_INTR_REG = &vi_regs->VI_INTR_REG;
    appCore.VI_V_CURRENT_LINE_REG = &vi_regs->VI_V_CURRENT_LINE_REG;
    appCore.VI_TIMING_REG = &vi_regs->VI_TIMING_REG;
    appCore.VI_V_SYNC_REG = &vi_regs->VI_V_SYNC_REG;
    appCore.VI_H_SYNC_REG = &vi_regs->VI_H_SYNC_REG;
    appCore.VI_LEAP_REG = &vi_regs->VI_LEAP_REG;
    appCore.VI_H_START_REG = &vi_regs->VI_H_START_REG;
    appCore.VI_V_START_REG = &vi_regs->VI_V_START_REG;
    appCore.VI_V_BURST_REG = &vi_regs->VI_V_BURST_REG;
    appCore.VI_X_SCALE_REG = &vi_regs->VI_X_SCALE_REG;
    appCore.VI_Y_SCALE_REG = &vi_regs->VI_Y_SCALE_REG;

    // Set up the RT64 application configuration fields.
    RT64::ApplicationConfiguration appConfig;
    appConfig.useConfigurationFile = false;

    // A lost graphics device (driver reset) ends the game with a message instead of a crash.
    RT64::renderDeviceLostHandler = sp::gpu_lost;
    RT64::renderDeviceTrace = sp::gpu_trace.load();

    // Create the RT64 application.
    app = std::make_unique<RT64::Application>(appCore, appConfig);

    // Set initial user config settings based on the current settings.
    ultramodern::renderer::GraphicsConfig cur_config;
    {
        std::lock_guard lock{ config_mutex };
        cur_config = ultramodern::renderer::get_graphics_config();
        sp::renderer::config_applied.store(config_number);
    }
    last_applied = cur_config;
    set_application_user_config(app.get(), cur_config);
    app->userConfig.developerMode = debug;
    // Force gbi depth branches to prevent LODs from kicking in.
    app->enhancementConfig.f3dex.forceBranch = true;
    // Scale LODs based on the output resolution.
    app->enhancementConfig.textureLOD.scale = true;
    // Test aid: SP_PRESENT_MODE=console|skip|early (RT64 default: skip, SkipBuffering).
    if (const char* mode = std::getenv("SP_PRESENT_MODE")) {
        using Mode = RT64::EnhancementConfiguration::Presentation::Mode;
        app->enhancementConfig.presentation.mode = std::strcmp(mode, "console") == 0 ? Mode::Console
            : std::strcmp(mode, "early") == 0 ? Mode::PresentEarly : Mode::SkipBuffering;
        fprintf(stderr, "[sp] present mode %s\n", mode);
    }
    // Pick an API if the user has set an override.
    switch (cur_config.api_option) {
        case ultramodern::renderer::GraphicsApi::D3D12:
            app->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::D3D12;
            break;
        case ultramodern::renderer::GraphicsApi::Vulkan:
            app->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::Vulkan;
            break;
        case ultramodern::renderer::GraphicsApi::Metal:
            app->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::Metal;
            break;
        case ultramodern::renderer::GraphicsApi::Auto:
            app->userConfig.graphicsAPI = RT64::UserConfiguration::GraphicsAPI::Automatic;
            break;
    }

    // Set up the RT64 application.
    uint32_t thread_id = 0;
#ifdef _WIN32
    thread_id = window_handle.thread_id;
#endif
    setup_result = map_setup_result(app->setup(thread_id));
    // Get the API that RT64 chose.
    chosen_api = map_graphics_api(app->chosenGraphicsAPI);
    sp::gpu_trace = RT64::renderDeviceLastSteps.load() != nullptr;
    if (setup_result != ultramodern::renderer::SetupResult::Success) {
        app = nullptr;
        return;
    }

    // Set the application's fullscreen state.
    app->setFullScreen(cur_config.wm_option == ultramodern::renderer::WindowMode::Fullscreen);

    // The MSAA sample counts the device takes for the formats RT64 renders with: the same
    // check RT64's setup makes (rt64_application.cpp), which turns a count outside them off.
    // update_config applies the same rule to menu changes.
    {
        const bool hdr = app->shaderLibrary != nullptr && app->shaderLibrary->usesHDR;
        RT64::RenderSampleCounts color_sample_counts = app->device->getSampleCountsSupported(RT64::RenderTarget::colorBufferFormat(hdr));
        RT64::RenderSampleCounts depth_sample_counts = app->device->getSampleCountsSupported(RT64::RenderTarget::depthBufferFormat());
        device_msaa_counts = color_sample_counts & depth_sample_counts;
        device_max_msaa = compute_max_supported_aa(device_msaa_counts);
    }
    sample_positions_supported = app->device->getCapabilities().sampleLocations;

    // Settings over the card's video memory (settings.cfg, or a bigger card before): lowered now,
    // before any render target is made.
    if (const std::string lowered = fit_render_memory(app.get()); !lowered.empty()) {
        fprintf(stderr, "[sp] %s\n", lowered.c_str());
        app->updateUserConfig(true);
        app->updateMultisampling();
    }

    high_precision_fb_enabled = app->shaderLibrary->usesHDR;
}

sp::renderer::RT64Context::~RT64Context() = default;

// SP_TRACE_DL: walk an F3DEX2 display list and its sub-lists, and print every command
// that carries an address outside KSEG0 RDRAM (0x80000000..0x807FFFFF).
// RDRAM words are stored host-endian, so a plain 32-bit read gives the value.
static void trace_dl(const uint8_t* rdram, uint32_t address, int depth) {
    if (depth > 10 || (address >> 23) != (0x80000000u >> 23)) {
        fprintf(stderr, "[sp]   %*sdl at %08X not followed\n", depth * 2, "", address);
        return;
    }
    const uint32_t* words = reinterpret_cast<const uint32_t*>(rdram + (address & 0x7FFFFF));
    for (int i = 0; i < 20000; i++) {
        uint32_t w0 = words[i * 2];
        uint32_t w1 = words[i * 2 + 1];
        uint32_t op = w0 >> 24;
        // Vertices, DL calls, matrices, moves, texture / depth / colour image sets.
        bool has_addr = op == 0x01 || op == 0xDE || op == 0xDA || op == 0xDC || op == 0xFD || op == 0xFE || op == 0xFF;
        static uint32_t last_timg[2];
        if (op == 0xFD) {
            last_timg[0] = w0;
            last_timg[1] = w1;
        }
        if (has_addr && (w1 >> 23) != (0x80000000u >> 23)) {
            fprintf(stderr, "[sp]   %*s%08X+%d: %08X %08X\n", depth * 2, "", address, i, w0, w1);
        }
        if (op == 0xF0) {
            // LoadTLUT, with the texture image it reads from.
            fprintf(stderr, "[sp]   %*s%08X+%d: loadtlut %08X %08X  timg %08X %08X\n", depth * 2, "", address, i, w0, w1, last_timg[0], last_timg[1]);
        }
        if (op == 0xDE) {
            trace_dl(rdram, w1, depth + 1);
            if ((w0 >> 16) & 0xFF) {
                return; // branch, not call
            }
        }
        if (op == 0xDF) {
            return;
        }
    }
}

// SP_DL_RECTS=n: at the n-th display list, print every rectangle, scissor, fill colour,
// colour image and viewport command, with the call depth. Used to find 2D edge elements.
static void dump_rects(const uint8_t* rdram, uint32_t address, int depth) {
    if (depth > 10 || (address >> 23) != (0x80000000u >> 23)) {
        return;
    }
    const uint32_t* words = reinterpret_cast<const uint32_t*>(rdram + (address & 0x7FFFFF));
    for (int i = 0; i < 20000; i++) {
        uint32_t w0 = words[i * 2];
        uint32_t w1 = words[i * 2 + 1];
        uint32_t op = w0 >> 24;
        if (op == 0xF6 || op == 0xE4 || op == 0xE5) {
            fprintf(stderr, "[sp] %*s%s %08X+%d: x %.2f..%.2f y %.2f..%.2f\n", depth * 2, "", op == 0xF6 ? "fillrect" : "texrect", address, i,
                ((w1 >> 12) & 0xFFF) / 4.0, ((w0 >> 12) & 0xFFF) / 4.0, (w1 & 0xFFF) / 4.0, (w0 & 0xFFF) / 4.0);
        }
        else if (op == 0xED) {
            fprintf(stderr, "[sp] %*sscissor %08X+%d: x %.2f..%.2f y %.2f..%.2f\n", depth * 2, "", address, i,
                ((w0 >> 12) & 0xFFF) / 4.0, ((w1 >> 12) & 0xFFF) / 4.0, (w0 & 0xFFF) / 4.0, (w1 & 0xFFF) / 4.0);
        }
        else if (op == 0xF7 || op == 0xFF || op == 0xFE || op == 0xEF || op == 0xE2 || op == 0xE3) {
            fprintf(stderr, "[sp] %*s%s %08X+%d: %08X %08X\n", depth * 2, "", op == 0xF7 ? "fillcolor" : op == 0xFF ? "cimg" : op == 0xFE ? "zimg" : "othermode", address, i, w0, w1);
        }
        else if (op == 0xDC && ((w0 & 0xFF) == 8)) {
            const int16_t* vp = reinterpret_cast<const int16_t*>(rdram + (w1 & 0x7FFFFF));
            // Words are host-endian, so the two 16-bit halves of each word are swapped.
            fprintf(stderr, "[sp] %*sviewport %08X+%d: scale %d %d trans %d %d\n", depth * 2, "", address, i, vp[1], vp[0], vp[5], vp[4]);
        }
        else if (op == 0x05 || op == 0x06 || op == 0x07) {
            static uint32_t last;
            if (last != address) {
                fprintf(stderr, "[sp] %*stris in %08X\n", depth * 2, "", address);
                last = address;
            }
        }
        // SP_DL_GEOM=1 adds matrices, vertex loads (with bounds) and display list calls.
        static const bool geom = std::getenv("SP_DL_GEOM") != nullptr;
        if (geom && op == 0xDA && (w1 >> 23) == (0x80000000u >> 23)) {
            const uint32_t* m = reinterpret_cast<const uint32_t*>(rdram + (w1 & 0x7FFFFF));
            float f[16];
            for (int k = 0; k < 16; k++) {
                int16_t whole = (int16_t)(k & 1 ? m[k / 2] & 0xFFFF : m[k / 2] >> 16);
                uint16_t frac = (uint16_t)(k & 1 ? m[8 + k / 2] & 0xFFFF : m[8 + k / 2] >> 16);
                f[k] = whole + frac / 65536.0f;
            }
            uint32_t params = (w0 & 0xFF) ^ 1;
            fprintf(stderr, "[sp] %*smtx %08X+%d: %s %s %s at %08X\n", depth * 2, "", address, i,
                params & 4 ? "proj" : "model", params & 2 ? "load" : "mul", params & 1 ? "push" : "nopush", w1);
            for (int r = 0; r < 4; r++) {
                fprintf(stderr, "[sp] %*s    %10.4f %10.4f %10.4f %10.4f\n", depth * 2, "", f[r * 4], f[r * 4 + 1], f[r * 4 + 2], f[r * 4 + 3]);
            }
        }
        else if (geom && op == 0xD8) {
            fprintf(stderr, "[sp] %*spopmtx %08X+%d\n", depth * 2, "", address, i);
        }
        else if (geom && op == 0x01 && (w1 >> 23) == (0x80000000u >> 23)) {
            int count = (w0 >> 12) & 0xFF;
            const uint32_t* v = reinterpret_cast<const uint32_t*>(rdram + (w1 & 0x7FFFFF));
            int lo[3] = { 32767, 32767, 32767 }, hi[3] = { -32768, -32768, -32768 };
            for (int k = 0; k < count; k++) {
                int p[3] = { (int16_t)(v[k * 4] >> 16), (int16_t)(v[k * 4] & 0xFFFF), (int16_t)(v[k * 4 + 1] >> 16) };
                for (int a = 0; a < 3; a++) {
                    lo[a] = std::min(lo[a], p[a]);
                    hi[a] = std::max(hi[a], p[a]);
                }
            }
            fprintf(stderr, "[sp] %*svtx %08X+%d: %d at %08X x %d..%d y %d..%d z %d..%d\n", depth * 2, "", address, i, count, w1,
                lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
        }
        else if (geom && op == 0xDE) {
            fprintf(stderr, "[sp] %*s%s %08X+%d: %08X\n", depth * 2, "", (w0 >> 16) & 0xFF ? "branch" : "call", address, i, w1);
        }
        else if (geom && (op == 0xFD || op == 0xD9 || op == 0xFC)) {
            fprintf(stderr, "[sp] %*s%s %08X+%d: %08X %08X\n", depth * 2, "", op == 0xFD ? "timg" : op == 0xD9 ? "geommode" : "combine", address, i, w0, w1);
        }
        if (op == 0xDE) {
            dump_rects(rdram, w1, depth + 1);
            if ((w0 >> 16) & 0xFF) {
                return;
            }
        }
        if (op == 0xDF) {
            return;
        }
    }
}

// Widescreen backdrop walls.
// The title and menu scenes draw their star sky as a flat grid of identical tiles
// (one model matrix + one display list call per tile) sized for a 4:3 view. In a wide
// window the grid ends at the old 4:3 edges. widen_backdrop() finds such a grid in the
// top-level display list and draws it again, shifted left and right by its own width.
// Each tile's call is redirected to a small stub list built in spare memory above the
// game's 8 MB: call tile, (shifted matrix, call tile) per copy, original matrix, end.
namespace {
    struct TileDraw {
        uint32_t call_index;
        uint32_t target;
        uint32_t mtx_w0;
        uint32_t mtx_addr;
        int proj;
        float x, y, z;
        float along; // position along the wall, set in pass 2
    };

    // Physical range used for the stubs. RT64 addresses 16 MB; the game owns the first 8.
    constexpr uint32_t scratch_begin = 0x00800000;
    constexpr uint32_t scratch_end = 0x00C00000;
    uint32_t scratch_next = scratch_begin;

    bool in_game_ram(uint32_t address) {
        return (address >> 23) == (0x80000000u >> 23);
    }

    void read_mtx(const uint8_t* rdram, uint32_t address, float f[16]) {
        const uint32_t* m = reinterpret_cast<const uint32_t*>(rdram + (address & 0x7FFFFF));
        for (int k = 0; k < 16; k++) {
            int16_t whole = (int16_t)(k & 1 ? m[k / 2] & 0xFFFF : m[k / 2] >> 16);
            uint16_t frac = (uint16_t)(k & 1 ? m[8 + k / 2] & 0xFFFF : m[8 + k / 2] >> 16);
            f[k] = whole + frac / 65536.0f;
        }
    }

    float ndc_x(const float p[16], float x, float y, float z) {
        float cx = x * p[0] + y * p[4] + z * p[8] + p[12];
        float cw = x * p[3] + y * p[7] + z * p[11] + p[15];
        return cw > 1.0f ? cx / cw : 1000.0f;
    }
}

static void widen_backdrop(uint8_t* rdram, uint32_t dl_address, float widen) {
    static std::vector<TileDraw> draws;
    static std::vector<std::array<float, 16>> projections;
    static std::vector<TileDraw> wall;
    draws.clear();
    projections.clear();
    if (!in_game_ram(dl_address)) {
        return;
    }

    // Pass 1: collect "load model matrix, then call" pairs of the top-level list.
    uint32_t* words = reinterpret_cast<uint32_t*>(rdram + (dl_address & 0x7FFFFF));
    uint32_t mtx_w0 = 0, mtx_addr = 0;
    bool mtx_fresh = false;
    for (uint32_t i = 0; i < 20000; i++) {
        uint32_t w0 = words[i * 2];
        uint32_t w1 = words[i * 2 + 1];
        uint32_t op = w0 >> 24;
        if (op == 0xDA) {
            uint32_t params = (w0 & 0xFF) ^ 1; // 1 push, 2 load, 4 projection
            if (!in_game_ram(w1)) {
                mtx_fresh = false;
            }
            else if (params & 4) {
                std::array<float, 16> p{};
                if (params & 2) {
                    read_mtx(rdram, w1, p.data());
                }
                projections.push_back(p); // a multiplied projection is left as zeros: not usable
            }
            else {
                mtx_fresh = (params & 3) == 2;
                mtx_w0 = w0;
                mtx_addr = w1;
            }
        }
        else if (op == 0xDE) {
            if ((w0 >> 16) & 0xFF) {
                break;
            }
            if (mtx_fresh && in_game_ram(w1) && !projections.empty()) {
                draws.push_back({ i, w1, mtx_w0, mtx_addr, (int)projections.size() - 1, 0.0f, 0.0f, 0.0f, 0.0f });
            }
            mtx_fresh = false;
        }
        else if (op == 0xDF) {
            break;
        }
    }
    if (draws.size() < 40) {
        return;
    }

    // Pass 2: test every call target that is drawn 40 times or more. The draws are grouped by
    // target in one sort (stable, so each group keeps list order); before, each distinct target
    // rescanned the rest of the list.
    static std::vector<uint32_t> order;
    order.resize(draws.size());
    for (uint32_t k = 0; k < (uint32_t)order.size(); k++) {
        order[k] = k;
    }
    std::stable_sort(order.begin(), order.end(), [](uint32_t a, uint32_t b) { return draws[a].target < draws[b].target; });
    for (size_t group = 0, group_end = 0; group < order.size(); group = group_end) {
        group_end = group;
        while (group_end < order.size() && draws[order[group_end]].target == draws[order[group]].target) {
            group_end++;
        }
        if (group_end - group < 40) {
            continue;
        }
        wall.clear();
        for (size_t k = group; k < group_end; k++) {
            wall.push_back(draws[order[k]]);
        }

        // Same projection, same rotation and scale for every tile.
        float base[16];
        read_mtx(rdram, wall[0].mtx_addr, base);
        bool flat = true;
        for (TileDraw& tile : wall) {
            float f[16];
            read_mtx(rdram, tile.mtx_addr, f);
            for (int k = 0; k < 12 && flat; k++) {
                flat = std::fabs(f[k] - base[k]) < 0.002f;
            }
            flat = flat && f[15] == 1.0f && tile.proj == wall[0].proj;
            tile.x = f[12];
            tile.y = f[13];
            tile.z = f[14];
            if (!flat) {
                break;
            }
        }
        if (!flat) {
            continue;
        }

        // The tiles must stand in one vertical plane. Its horizontal direction runs between
        // the two tiles that are furthest apart on the longer of the x and z ranges.
        const TileDraw* low = &wall[0];
        const TileDraw* high = &wall[0];
        float min_x = wall[0].x, max_x = wall[0].x, min_z = wall[0].z, max_z = wall[0].z;
        for (const TileDraw& tile : wall) {
            min_x = std::min(min_x, tile.x);
            max_x = std::max(max_x, tile.x);
            min_z = std::min(min_z, tile.z);
            max_z = std::max(max_z, tile.z);
        }
        bool along_x = max_x - min_x >= max_z - min_z;
        for (const TileDraw& tile : wall) {
            if ((along_x ? tile.x : tile.z) < (along_x ? low->x : low->z)) {
                low = &tile;
            }
            if ((along_x ? tile.x : tile.z) > (along_x ? high->x : high->z)) {
                high = &tile;
            }
        }
        float dir_x = high->x - low->x, dir_z = high->z - low->z;
        float length = std::sqrt(dir_x * dir_x + dir_z * dir_z);
        if (length < 4.0f) {
            continue;
        }
        dir_x /= length;
        dir_z /= length;
        float origin_x = low->x, origin_z = low->z, origin_y = low->y;
        for (TileDraw& tile : wall) {
            tile.along = (tile.x - origin_x) * dir_x + (tile.z - origin_z) * dir_z;
            float off_plane = (tile.x - origin_x) * dir_z - (tile.z - origin_z) * dir_x;
            flat = flat && std::fabs(off_plane) < 1.0f;
        }
        if (!flat) {
            continue;
        }

        // Columns: clusters of positions along the wall. Some scenes shift single tiles a
        // little along the wall, so a column is a cluster, not one exact value.
        // Need 4 or more columns, evenly spaced, each with the same 2 or more tiles.
        static std::vector<float> sorted;
        sorted.clear();
        for (const TileDraw& tile : wall) {
            sorted.push_back(tile.along);
        }
        std::sort(sorted.begin(), sorted.end());
        float widest_gap = 0.0f;
        for (size_t k = 1; k < sorted.size(); k++) {
            widest_gap = std::max(widest_gap, sorted[k] - sorted[k - 1]);
        }
        if (widest_gap < 1.0f) {
            continue;
        }
        float centres[64];
        int column_count = 0;
        size_t column_tiles = 0;
        bool grid = true;
        for (size_t begin = 0; begin < sorted.size() && grid;) {
            size_t end = begin + 1;
            while (end < sorted.size() && sorted[end] - sorted[end - 1] <= widest_gap * 0.5f) {
                end++;
            }
            if (column_count == 0) {
                column_tiles = end - begin;
            }
            grid = column_count < 64 && end - begin == column_tiles;
            if (grid) {
                centres[column_count++] = sorted[begin + (end - begin) / 2]; // median
            }
            begin = end;
        }
        if (!grid || column_count < 4 || column_tiles < 2) {
            continue;
        }
        float spacing = (centres[column_count - 1] - centres[0]) / (column_count - 1);
        for (int c = 0; c < column_count && grid; c++) {
            grid = std::fabs(centres[c] - (centres[0] + c * spacing)) < spacing * 0.25f;
        }
        if (!grid || spacing < 1.0f) {
            continue;
        }
        float period = spacing * column_count;

        // The grid must be a backdrop: it spans about the whole 4:3 picture, left to right.
        const float* proj = projections[wall[0].proj].data();
        float along_a = centres[0] - spacing * 0.5f;
        float along_b = centres[column_count - 1] + spacing * 0.5f;
        float edge_a = ndc_x(proj, origin_x + dir_x * along_a, origin_y, origin_z + dir_z * along_a);
        float edge_b = ndc_x(proj, origin_x + dir_x * along_b, origin_y, origin_z + dir_z * along_b);
        float left = std::min(edge_a, edge_b), right = std::max(edge_a, edge_b);
        if (left < -1.6f || left > -0.6f || right < 0.6f || right > 1.6f) {
            continue;
        }

        // Copies needed on each side to reach the window edge (2 % spare).
        float reach = std::min(-left, right);
        float width = right - left;
        int copies = 0;
        while (copies < 3 && reach + copies * width < widen * 1.02f) {
            copies++;
        }
        if (copies == 0) {
            continue;
        }

        uint32_t stub_bytes = (3 + 4 * copies) * 8 + 2 * copies * 64;
        uint32_t total = stub_bytes * (uint32_t)wall.size();
        if (total > scratch_end - scratch_begin) {
            continue;
        }
        if (scratch_next + total > scratch_end) {
            scratch_next = scratch_begin;
        }
        for (const TileDraw& tile : wall) {
            uint32_t* stub = reinterpret_cast<uint32_t*>(rdram + scratch_next);
            uint32_t stub_address = 0x80000000u | scratch_next;
            uint32_t mtx_phys = scratch_next + (3 + 4 * copies) * 8;
            scratch_next += stub_bytes;
            const uint32_t* source = reinterpret_cast<const uint32_t*>(rdram + (tile.mtx_addr & 0x7FFFFF));
            *stub++ = 0xDE000000;
            *stub++ = tile.target;
            for (int k = 1; k <= copies; k++) {
                for (int side = -1; side <= 1; side += 2) {
                    uint32_t* m = reinterpret_cast<uint32_t*>(rdram + mtx_phys);
                    std::memcpy(m, source, 64);
                    // Translation x and z are matrix elements 12 and 14, in 16.16 fixed point.
                    int32_t fixed_x = (int32_t)std::lround((tile.x + side * k * period * dir_x) * 65536.0);
                    int32_t fixed_z = (int32_t)std::lround((tile.z + side * k * period * dir_z) * 65536.0);
                    m[6] = (m[6] & 0x0000FFFF) | ((uint32_t)(fixed_x >> 16) << 16);
                    m[14] = (m[14] & 0x0000FFFF) | ((uint32_t)(fixed_x & 0xFFFF) << 16);
                    m[7] = (m[7] & 0x0000FFFF) | ((uint32_t)(fixed_z >> 16) << 16);
                    m[15] = (m[15] & 0x0000FFFF) | ((uint32_t)(fixed_z & 0xFFFF) << 16);
                    *stub++ = tile.mtx_w0;
                    *stub++ = 0x80000000u | mtx_phys;
                    *stub++ = 0xDE000000;
                    *stub++ = tile.target;
                    mtx_phys += 64;
                }
            }
            *stub++ = tile.mtx_w0;
            *stub++ = tile.mtx_addr;
            *stub++ = 0xDF000000;
            *stub++ = 0;
            words[tile.call_index * 2 + 1] = stub_address;
        }
    }
}

namespace {
    std::atomic<uint32_t> render_backlog_max{ 0 }, present_backlog_max{ 0 };
    std::atomic<uint32_t> frame_wait_timeouts{ 0 };   // send_dl's wait gave up (200 ms)
}

// log_level = verbose: how far the picture is behind the game. Graphics thread (it alone
// advances state->workloadId and state->presentId).
static void note_backlog(RT64::Application* app) {
    uint64_t drawn = 0, shown = 0;
    {
        std::scoped_lock lock(app->workloadQueue->workloadIdMutex);
        drawn = app->workloadQueue->workloadId;
    }
    {
        std::scoped_lock lock(app->presentQueue->completedPresentIdMutex);
        shown = app->presentQueue->completedPresentId;
    }
    const uint32_t render = (uint32_t)(app->state->workloadId - drawn);
    const uint32_t present = (uint32_t)(app->state->presentId - shown);
    uint32_t old = render_backlog_max.load();
    while (render > old && !render_backlog_max.compare_exchange_weak(old, render)) {}
    old = present_backlog_max.load();
    while (present > old && !present_backlog_max.compare_exchange_weak(old, present)) {}
}

void sp::renderer::RT64Context::send_dl(const OSTask* task) {
    // Widescreen: repeat flat backdrop grids (star sky) out to the window edges.
    static const bool backdrop_off = std::getenv("SP_NO_BACKDROP_WIDEN") != nullptr;
    float widen = sp::window_aspect.load(std::memory_order_relaxed) / (4.0f / 3.0f);
    if (widen > 1.001f && !backdrop_off) {
        widen_backdrop(app->core.RDRAM, (uint32_t)task->t.data_ptr, widen);
    }
    // SP_DL_RECTS=ms: dump the first display list sent after that many milliseconds.
    static const int rect_dump_at = std::getenv("SP_DL_RECTS") ? std::atoi(std::getenv("SP_DL_RECTS")) : 0;
    static const auto dump_clock_start = std::chrono::steady_clock::now();
    static bool rects_dumped = false;
    if (rect_dump_at > 0 && !rects_dumped && std::chrono::steady_clock::now() - dump_clock_start >= std::chrono::milliseconds(rect_dump_at)) {
        rects_dumped = true;
        dump_rects(app->core.RDRAM, (uint32_t)task->t.data_ptr, 0);
        fflush(stderr);
    }
    static int dl_log = std::getenv("SP_TRACE") ? 20 : 0;
    if (dl_log > 0) {
        dl_log--;
        fprintf(stderr, "[sp] gfx task ucode=%08X data=%08X dl=%08X\n", (uint32_t)task->t.ucode, (uint32_t)task->t.ucode_data, (uint32_t)task->t.data_ptr);
        // SP_TRACE_DL=n: print the first n commands of the first display lists.
        // RDRAM words are stored host-endian, so a plain 32-bit read gives the value.
        static const bool trace_dl_on = std::getenv("SP_TRACE_DL") != nullptr;
        if (trace_dl_on) {
            trace_dl(app->core.RDRAM, (uint32_t)task->t.data_ptr, 0);
        }
    }
    // Debug ring: the list address and the last colour image the top-level list selects.
    uint32_t target_image = 0;
    static const bool want_target = std::getenv("SP_RING_DUMP") != nullptr || std::getenv("SP_TRACE") != nullptr || std::getenv("SP_MENU_DEBUG") != nullptr;
    if (want_target) {
        uint32_t list = (uint32_t)task->t.data_ptr;
        if ((list >> 23) == (0x80000000u >> 23)) {
            const uint32_t* w = reinterpret_cast<const uint32_t*>(app->core.RDRAM + (list & 0x7FFFFF));
            for (int i = 0; i < 20000 && (w[i * 2] >> 24) != 0xDF; i++) {
                if ((w[i * 2] >> 24) == 0xFF) {
                    target_image = w[i * 2 + 1];
                }
            }
        }
    }
    // In-game settings menu: appended to the list in place of its FullSync.
    sp::menu::draw(app->core.RDRAM, (uint32_t)task->t.data_ptr);
    last_task = *task;
    have_last_task = true;
    updates_since_list = 0;
    debug_last_cimg = target_image;
    sp_debug3("dl begin", (uint32_t)task->t.data_ptr, target_image, 0);
    app->state->rsp->reset();
    app->interpreter->loadUCodeGBI(task->t.ucode & 0x3FFFFFF, task->t.ucode_data & 0x3FFFFFF, true);
    app->processDisplayLists(app->core.RDRAM, task->t.data_ptr & 0x3FFFFFF, 0, true);
    sp_debug3("dl end", (uint32_t)task->t.data_ptr, 0, 0);
    note_backlog(app.get());
    // At most one game frame waits to be drawn behind the one RT64 is drawing: hold the game here
    // until the frame before this one is drawn (200 ms at most). Without it, on a GPU slower than
    // the game, the game ran up to 3 frames ahead and RT64's present thread skipped every other
    // picture (a newer present was always waiting): with 40 ms of extra drawing time, 12 pictures
    // a second at 24 game frames. With it every frame is shown (24 a second); the time from pad
    // read to drawn frame is the same either way, and on a fast GPU nothing changes (measured with
    // a slowed render thread, 2026-12-18).
    {
        const uint64_t want = app->state->workloadId > 1 ? app->state->workloadId - 1 : 0;
        std::unique_lock lock(app->workloadQueue->workloadIdMutex);
        const bool drawn = app->workloadQueue->workloadIdCondition.wait_for(lock, std::chrono::milliseconds(200),
            [&] { return app->workloadQueue->workloadId >= want || !app->workloadQueue->threadsRunning; });
        if (!drawn) {
            frame_wait_timeouts.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

void sp::renderer::RT64Context::update_screen() {
    recheck_render_memory(app.get());
    // The settings menu holds the game: no new display lists arrive. Draw the last frame again
    // with the menu's current state, so the menu still moves on screen.
    updates_since_list++;
    static int debug_lines = 0;
    static const bool debug = std::getenv("SP_MENU_DEBUG") != nullptr;
    if (debug && sp::menu::is_open() && debug_lines++ < 12) {
        fprintf(stderr, "[sp] update_screen: since list %d, held %d, have task %d, target %08X, origin %08X, width %u\n", updates_since_list,
            (int)ultramodern_hold_retrace.load(), (int)have_last_task, debug_last_cimg,
            (uint32_t)ultramodern::renderer::get_vi_regs()->VI_ORIGIN_REG, (uint32_t)ultramodern::renderer::get_vi_regs()->VI_WIDTH_REG);
    }
    static const int gate = std::getenv("SP_MENU_GATE") ? std::atoi(std::getenv("SP_MENU_GATE")) : 4;
    bool replay = false;
    // Not while a config change asked for is still queued behind this update (a scale picked in
    // the menu): the next update, after it, redraws the menu at the new scale.
    const bool erasing = sp::menu::erase_owed();   // just closed: one last redraw, without it
    if (have_last_task && updates_since_list >= gate && ultramodern_hold_retrace.load(std::memory_order_relaxed) && (erasing || (sp::menu::is_open() && sp::menu::scale_ready())) &&
        sp::renderer::config_applied.load() >= sp::renderer::config_requested()) {
        // Only while the game's main loop waits for a message (see main_loop_queue); it then
        // stays in its receive until `replaying` is cleared below, after the present.
        {
            std::lock_guard lock{ main_loop_mutex };
            replay = main_loop_waiting;
            replaying = replay;
        }
        static int busy_lines = 0;
        if (!replay && busy_lines < 20) {
            busy_lines++;
            fprintf(stderr, "[sp] menu redraw skipped: the game's main loop is running\n");
        }
    }
    // Clears `replaying` and lets the main loop go on, also if the code below throws.
    struct ReplayEnd {
        bool active;
        ~ReplayEnd() {
            if (active) {
                std::lock_guard lock{ main_loop_mutex };
                replaying = false;
            }
        }
    } replay_end{ replay };
    if (replay) {
        sp::menu::draw(app->core.RDRAM, (uint32_t)last_task.t.data_ptr);
    }
    // Not drawn for this opening (it waits for its scale): the list may still hold the menu of
    // an earlier opening, so it is not replayed. This thread applies configs, so the scale cannot
    // change before the replay below.
    if (replay && (erasing || sp::menu::drawn_this_opening())) {
        app->state->rsp->reset();
        app->interpreter->loadUCodeGBI(last_task.t.ucode & 0x3FFFFFF, last_task.t.ucode_data & 0x3FFFFFF, true);
        app->processDisplayLists(app->core.RDRAM, last_task.t.data_ptr & 0x3FFFFFF, 0, true);
        // Show the buffer that was just drawn. The held game may not have swapped to its last
        // frame yet (it waits for a retrace first), and then the VI still points at the frame
        // before it. Same origin rule as update_vi in events.cpp: one row into the buffer.
        // The target comes from the menu's walk of the list: the colour image in force at the
        // list's FullSync. (The last one named in the top-level list alone can be another buffer.)
        static const bool no_origin = std::getenv("SP_MENU_NO_ORIGIN") != nullptr;
        uint32_t shown = sp::menu::last_target();
        if ((shown >> 24) == 0x80 && !no_origin) {
            ultramodern::renderer::ViRegs* vi = ultramodern::renderer::get_vi_regs();
            uint32_t bytes_per_pixel = (vi->VI_STATUS_REG & 0x3) == 0x3 ? 4 : 2;
            vi->VI_ORIGIN_REG = (shown & 0x00FFFFFF) + vi->VI_WIDTH_REG * bytes_per_pixel;
        }
    }
    // The present reads the frame the replay drew, still with the main loop waiting.
    app->updateScreen();
    note_backlog(app.get());
}

void sp::renderer::RT64Context::shutdown() {
    if (std::getenv("SP_STALL_QUIT") != nullptr) {   // test aid: a graphics driver that never returns
        std::this_thread::sleep_for(std::chrono::hours(1));
    }
    if (app != nullptr) {
        app->end();
    }
}

bool sp::renderer::RT64Context::update_config(const ultramodern::renderer::GraphicsConfig&, const ultramodern::renderer::GraphicsConfig&) {
    // The newest config with its number, read together: the caller's copy can be older than a
    // request already counted, and config_applied must name a config really in use.
    ultramodern::renderer::GraphicsConfig newest;
    uint64_t number;
    {
        std::lock_guard lock{ config_mutex };
        newest = ultramodern::renderer::get_graphics_config();
        number = config_number;
    }
    const bool changed = apply_config(last_applied, newest);
    last_applied = newest;
    // After updateUserConfig: every task this thread takes from now on is drawn with it.
    config_applied.store(number);
    return changed;
}

bool sp::renderer::RT64Context::apply_config(const ultramodern::renderer::GraphicsConfig& old_config, const ultramodern::renderer::GraphicsConfig& new_config) {
    if (old_config == new_config) {
        return false;
    }

    // Only the output filter or FXAA changed: the present reads them each picture, so hand them over
    // without updateUserConfig, which would discard the framebuffers and the interpolation state.
    ultramodern::renderer::GraphicsConfig same_filter = new_config;
    same_filter.filter_option = old_config.filter_option;
    same_filter.fxaa_option = old_config.fxaa_option;
    if (same_filter == old_config) {
        app->userConfig.filtering = to_rt64_filtering(new_config.filter_option);
        app->userConfig.fxaa = new_config.fxaa_option != 0;
        std::scoped_lock<std::mutex> configuration_lock(app->sharedQueueResources->configurationMutex);
        app->sharedQueueResources->userConfig.filtering = app->userConfig.filtering;
        app->sharedQueueResources->userConfig.fxaa = app->userConfig.fxaa;
        return true;
    }

    if (new_config.wm_option != old_config.wm_option) {
        app->setFullScreen(new_config.wm_option == ultramodern::renderer::WindowMode::Fullscreen);
    }

    const RT64::UserConfiguration::Antialiasing msaa_before = app->userConfig.antialiasing;
    set_application_user_config(app.get(), new_config);
    // A menu change to a sample count the GPU rejects rebuilt the render targets with it. Same
    // rule as RT64's start-up check, so a setting behaves the same live and after a restart.
    if ((device_msaa_counts & RT64::UserConfiguration::msaaSampleCount(app->userConfig.antialiasing)) == 0) {
        app->userConfig.antialiasing = RT64::UserConfiguration::Antialiasing::None;
    }
    // A scale or MSAA over the card's video memory is lowered before RT64 makes its targets; the
    // menu (if open) says so. The setting itself is kept, for a bigger card.
    if (const std::string lowered = fit_render_memory(app.get()); !lowered.empty()) {
        fprintf(stderr, "[sp] %s\n", lowered.c_str());
        sp::menu::note_if_open("Too little video memory: drawn lower");   // the footer holds about 38 characters
    }

    // A new render scale: RT64 reads it when its render thread starts a frame, so a frame queued
    // before (the last menu frame, say) would be drawn at the new one. Let those finish first
    // (the same wait updateMultisampling makes, from this thread).
    if (new_config.res_option != old_config.res_option || new_config.ds_option != old_config.ds_option) {
        app->workloadQueue->waitForWorkloadId(app->state->workloadId);
    }
    app->updateUserConfig(true);

    if (app->userConfig.antialiasing != msaa_before) {
        app->updateMultisampling();
    }
    return true;
}

void sp::renderer::RT64Context::enable_instant_present() {
    // Enable the present early presentation mode for minimal latency.
    app->enhancementConfig.presentation.mode = RT64::EnhancementConfiguration::Presentation::Mode::PresentEarly;

    app->updateEnhancementConfig();
}

uint32_t sp::renderer::RT64Context::get_display_framerate() const {
    return app->presentQueue->ext.sharedResources->swapChainRate;
}

float sp::renderer::RT64Context::get_resolution_scale() const {
    constexpr int ReferenceHeight = 240;
    switch (app->userConfig.resolution) {
        case RT64::UserConfiguration::Resolution::WindowIntegerScale:
            if (app->sharedQueueResources->swapChainHeight > 0) {
                return std::max(float((app->sharedQueueResources->swapChainHeight + ReferenceHeight - 1) / ReferenceHeight), 1.0f);
            }
            else {
                return 1.0f;
            }
        case RT64::UserConfiguration::Resolution::Manual:
            return float(app->userConfig.resolutionMultiplier);
        case RT64::UserConfiguration::Resolution::Original:
        default:
            return 1.0f;
    }
}

void sp::renderer::RT64Context::send_dummy_workload(uint32_t) {
    // Only used while no game is running. This port starts the game at once.
}

std::unique_ptr<ultramodern::renderer::RendererContext> sp::renderer::create_render_context(uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode) {
    return std::make_unique<sp::renderer::RT64Context>(rdram, window_handle, developer_mode);
}

void sp::gpu_log_last_steps() {
    if (void (*log)() = RT64::renderDeviceLastSteps.load()) {
        log();
    }
}

uint32_t sp::take_render_backlog() {
    return render_backlog_max.exchange(0);
}

uint32_t sp::take_present_backlog() {
    return present_backlog_max.exchange(0);
}

uint32_t sp::take_frame_wait_timeouts() {
    return frame_wait_timeouts.exchange(0);
}

uint64_t sp::late_pictures() {
    return RT64::latePictureCount().load(std::memory_order_relaxed);
}

uint64_t sp::presented_pictures() {
    return RT64::presentedPictureCount().load(std::memory_order_relaxed);
}
