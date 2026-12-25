// Native replacements for the parts of South Park's boot and libultra build that the
// generic runtime does not cover. Function names match names.txt (flag "i").
// See NOTES.md, "Memory layout".
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <vector>
#include <mutex>
#include <string>
#include <unordered_map>

#include "recomp.h"
#include "ultramodern/ultra64.h"
#include "ultramodern/ultramodern.hpp"
#include "ultramodern/renderer_context.hpp"
#include "librecomp/game.hpp"
#include "librecomp/overlays.hpp"

#include "sp_game.h"

extern "C" void SP_FUNC_GAME_MAIN(uint8_t* rdram, recomp_context* ctx);
extern "C" void osInitialize_recomp(uint8_t* rdram, recomp_context* ctx);
extern "C" void SP_FUNC_LEVEL_END(uint8_t* rdram, recomp_context* ctx);

namespace {
    // OS_EVENT_PI queue registered by the game. ultramodern has no PI event.
    std::atomic<PTR(OSMesgQueue)> pi_event_mq{ NULLPTR };
    std::atomic<OSMesg> pi_event_msg{ (OSMesg)0 };
    // OS_EVENT_AI queue. Kept here so the message is sent only when a buffer ends.
    std::atomic<PTR(OSMesgQueue)> ai_event_mq{ NULLPTR };
    std::atomic<OSMesg> ai_event_msg{ (OSMesg)0 };

    uint32_t stack_arg(uint8_t* rdram, recomp_context* ctx, int offset) {
        return (uint32_t)MEM_W(offset, ctx->r29);
    }
}

// ---------------------------------------------------------------------------
// Boot. Replaces the stub at 0x80000400: map TLB entry 31, clear BSS, set the
// stack, jump to the game's boot function.
// ---------------------------------------------------------------------------
uint8_t* sp::rdram_base = nullptr;

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx) {
    sp::rdram_base = rdram;
    // TLB entry 31: virtual 0x00200000..0x003FFFFF -> physical 0..0x1FFFFF.
    if (!recomp::map_tlb_view(0x00200000, 0x00000000, 0x00200000)) {
        ultramodern::error_handling::message_box("Failed to map the game's code view (TLB entry 31).");
        ULTRAMODERN_QUICK_EXIT();
    }

    // The runtime registered the functions at the KSEG0 load address. The game
    // calls them through the TLB view, so register them there as well.
    load_overlays(sp::main_rom, (int32_t)sp::main_vram, sp::main_size);
    load_overlays(sp::paged_rom, (int32_t)sp::paged_vram, sp::paged_size);

    // The game's boot function (0x0022BCE8) first re-reads the 1MB boot image from
    // the cartridge through KSEG1, word by word. The runtime has loaded it already,
    // so do the rest of that function here: clear the BSS, then
    // osInitialize, then the game's main (0x00209C34).
    std::memset(rdram + sp::bss_start, 0, sp::bss_end - sp::bss_start);

    ctx->r29 = (int32_t)0x803FFFC0 - 0x18;
    osInitialize_recomp(rdram, ctx);
    SP_FUNC_GAME_MAIN(rdram, ctx);
}

// ---------------------------------------------------------------------------
// TLB.
// osMapTLB(index, pageMask, vaddr, evenPaddr, oddPaddr, asid)
// ---------------------------------------------------------------------------
extern "C" void osMapTLB_sp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t index = (uint32_t)ctx->r4;
    uint32_t page_mask = (uint32_t)ctx->r5;
    uint32_t vaddr = (uint32_t)ctx->r6;
    uint32_t even = (uint32_t)ctx->r7;
    uint32_t odd = stack_arg(rdram, ctx, 0x10);
    uint32_t page_size = (page_mask + 0x2000) / 2;

    fprintf(stderr, "[sp] osMapTLB index=%u mask=%05X vaddr=%08X even=%08X odd=%08X\n",
        index, page_mask, vaddr, even, odd);

    if (page_size & 0xFFFF) {
        // 4KB pages belong to the demand pager, which only runs with 4MB of RAM.
        fprintf(stderr, "[sp] osMapTLB: page size %X is below 64KB, not mapped\n", page_size);
        return;
    }
    if (even != 0xFFFFFFFFu && !recomp::map_tlb_view(vaddr, even, page_size)) {
        fprintf(stderr, "[sp] osMapTLB: even page map failed\n");
    }
    if (odd != 0xFFFFFFFFu && !recomp::map_tlb_view(vaddr + page_size, odd, page_size)) {
        fprintf(stderr, "[sp] osMapTLB: odd page map failed\n");
    }
}

extern "C" void osUnmapTLB_sp(uint8_t* rdram, recomp_context* ctx) {
    fprintf(stderr, "[sp] osUnmapTLB index=%u (ignored)\n", (uint32_t)ctx->r4);
}

// ---------------------------------------------------------------------------
// PI. The game has no PI manager: its own thread calls osPiRawStartDma and then
// waits on the OS_EVENT_PI queue.
// ---------------------------------------------------------------------------
extern "C" void osSetEventMesg_sp(uint8_t* rdram, recomp_context* ctx) {
    OSEvent event = (OSEvent)ctx->r4;
    PTR(OSMesgQueue) mq = (PTR(OSMesgQueue))ctx->r5;
    OSMesg msg = (OSMesg)ctx->r6;
    if (event == OS_EVENT_PI) {
        pi_event_mq = mq;
        pi_event_msg = msg;
    }
    if (event == OS_EVENT_AI) {
        // Not forwarded: ultramodern would send this message on every VI. The game
        // needs it only when a buffer finishes. See sp::audio_vi_tick.
        ai_event_mq = mq;
        ai_event_msg = msg;
        return;
    }
    osSetEventMesg(rdram, event, mq, msg);
}

// s32 osPiRawStartDma(s32 direction, u32 devAddr, void* dramAddr, u32 size)
extern "C" void osPiRawStartDma_sp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t direction = (uint32_t)ctx->r4;
    uint32_t dev_addr = (uint32_t)ctx->r5;
    gpr dram_addr = ctx->r6;
    uint32_t size = (uint32_t)ctx->r7;

    static int dma_log = std::getenv("SP_TRACE") ? 400 : 0;
    if (dma_log > 0) {
        dma_log--;
        fprintf(stderr, "[sp] pi dma dir=%u rom=%08X ram=%08X size=%X\n", direction, dev_addr, (uint32_t)dram_addr, size);
    }
    if (direction == 0) {
        // osRomBase | devAddr, as a physical cartridge address.
        uint32_t physical = 0x10000000u | (dev_addr & 0x0FFFFFFFu);
        recomp::do_rom_read(rdram, dram_addr, physical, size);
    }
    else {
        fprintf(stderr, "[sp] osPiRawStartDma: write to cart %08X ignored\n", dev_addr);
    }

    // The PI interrupt.
    PTR(OSMesgQueue) mq = pi_event_mq.load();
    if (mq != NULLPTR) {
        osSendMesg(rdram, mq, pi_event_msg.load(), OS_MESG_NOBLOCK);
    }
    ctx->r2 = 0;
}

// s32 osPiRawReadIo(u32 devAddr, u32* data)
extern "C" void osPiRawReadIo_sp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t dev_addr = (uint32_t)ctx->r4;
    recomp::do_rom_pio(rdram, ctx->r5, 0x10000000u | (dev_addr & 0x0FFFFFFFu));
    ctx->r2 = 0;
}

// ---------------------------------------------------------------------------
// SI access queue. The runtime serialises controller access itself.
// ---------------------------------------------------------------------------
extern "C" void __osSiCreateAccessQueue_sp(uint8_t*, recomp_context*) {}
extern "C" void __osSiGetAccess_sp(uint8_t*, recomp_context*) {}
extern "C" void __osSiRelAccess_sp(uint8_t*, recomp_context*) {}

// Controller Pak raw access (__osContRamRead_sp and friends) is in sp_pak.cpp.

// ---------------------------------------------------------------------------
// Odds and ends.
// ---------------------------------------------------------------------------
extern "C" void __osGetCurrFaultedThread_sp(uint8_t*, recomp_context* ctx) { ctx->r2 = 0; }
extern "C" void __osGetSR_sp(uint8_t*, recomp_context* ctx) { ctx->r2 = 0; }
extern "C" void __osSetSR_sp(uint8_t*, recomp_context*) {}
extern "C" void osLeoDiskInit_sp(uint8_t*, recomp_context* ctx) { ctx->r2 = 0; }


// ---------------------------------------------------------------------------
// AI. The audio thread (0x0026E43C) submits buffers until osAiGetStatus reports
// AI_STATUS_FIFO_FULL. The hardware FIFO holds two buffers: the one playing and
// one waiting. Report "full" while more than one buffer's worth is still queued.
// ---------------------------------------------------------------------------
namespace {
    std::atomic<uint32_t> last_ai_buffer_bytes{ 0 };
    // Buffers the game believes are in the AI FIFO (0..2).
    std::atomic<int> ai_fifo_count{ 0 };

    // Buffers still unplayed, judged from the bytes the host has left to play.
    int ai_buffers_left() {
        uint32_t remaining = ultramodern::get_remaining_audio_bytes();
        uint32_t one_buffer = last_ai_buffer_bytes.load();
        if (remaining == 0 || one_buffer == 0) {
            return 0;
        }
        return remaining > one_buffer ? 2 : 1;
    }
}

extern "C" void osAiSetNextBuffer_sp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t bytes = (uint32_t)ctx->r5;
    last_ai_buffer_bytes = bytes;
    ultramodern::queue_audio_buffer(rdram, (PTR(s16))ctx->r4, bytes);
    // One atomic step: the VI thread lowers the count at the same time (audio_vi_tick).
    int count = ai_fifo_count.load();
    while (count < 2 && !ai_fifo_count.compare_exchange_weak(count, count + 1)) {
    }
    ctx->r2 = 0;
}

extern "C" void osAiGetStatus_sp(uint8_t*, recomp_context* ctx) {
    constexpr uint32_t AI_STATUS_FIFO_FULL = 0x80000000u;
    constexpr uint32_t AI_STATUS_DMA_BUSY = 0x40000000u;
    int left = ai_buffers_left();
    uint32_t status = 0;
    if (left > 0) {
        status |= AI_STATUS_DMA_BUSY;
    }
    if (left >= 2) {
        status |= AI_STATUS_FIFO_FULL;
    }
    ctx->r2 = (int32_t)status;
}

// Called on every VI from the runtime's VI thread. Raises the AI interrupt
// (the OS_EVENT_AI message) once for each buffer that has finished playing.
void sp::audio_vi_tick() {
    // SP_TRACE_VI: print the VI registers whenever they change (first 200 changes).
    static const bool trace_vi = std::getenv("SP_TRACE_VI") != nullptr;
    if (trace_vi) {
        static ultramodern::renderer::ViRegs last{};
        static int budget = 200;
        const ultramodern::renderer::ViRegs& regs = *ultramodern::renderer::get_vi_regs();
        if (budget > 0 && std::memcmp(&last, &regs, sizeof(regs)) != 0) {
            budget--;
            last = regs;
            fprintf(stderr, "[sp] vi status=%08X origin=%08X width=%u vsync=%u vstart=%08X hstart=%08X xscale=%08X yscale=%08X\n",
                regs.VI_STATUS_REG, regs.VI_ORIGIN_REG, regs.VI_WIDTH_REG, regs.VI_V_SYNC_REG,
                regs.VI_V_START_REG, regs.VI_H_START_REG, regs.VI_X_SCALE_REG, regs.VI_Y_SCALE_REG);
        }
    }
    // Read the count first, then measure what is left: the game queues the samples before it
    // raises the count, so a buffer queued in between is already in `left`. If the count
    // changes before the exchange, measure again: never retire a buffer on an old reading.
    // One AI event goes out for each buffer that finished (two can finish in one VI).
    int count = ai_fifo_count.load();
    int left = ai_buffers_left();
    while (left < count && !ai_fifo_count.compare_exchange_weak(count, left)) {
        left = ai_buffers_left();
    }
    if (left < count) {
        PTR(OSMesgQueue) mq = ai_event_mq.load();
        for (int i = left; i < count && mq != NULLPTR; i++) {
            ultramodern::enqueue_external_message_src(mq, ai_event_msg.load(), false, ultramodern::EventMessageSource::Ai);
        }
    }
}

// ---------------------------------------------------------------------------
// Demand-paged ROM regions. The game's VM thread hands out virtual address
// ranges (the first at 0x00480000) that mirror a ROM range, and on hardware
// fills them 4KB at a time from TLB miss faults. Recompiled code cannot fault,
// so the whole region is filled when it is registered. See NOTES.md.
// ---------------------------------------------------------------------------
extern "C" void sp_vm_region_mapped(uint8_t* rdram, recomp_context* ctx) {
    uint32_t vaddr = (uint32_t)ctx->r2;
    uint32_t size = (uint32_t)ctx->r18;
    uint32_t rom_offset = (uint32_t)ctx->r19;
    uint32_t bytes = (size + 0xFFF) & ~0xFFFu;

    fprintf(stderr, "[sp] vm region: vaddr=%08X size=%X rom=%X\n", vaddr, size, rom_offset);

    // Views of RDRAM: 0x00200000..0x003FFFFF (main) and 0x00400000..0x0047FFFF (paged code).
    // Regions are handed out from 0x00480000 up.
    if (vaddr < 0x00480000u && vaddr + bytes > 0x00200000u) {
        fprintf(stderr, "[sp] vm region overlaps a code view, not mapped\n");
        return;
    }
    if (!recomp::commit_virtual(vaddr, bytes)) {
        fprintf(stderr, "[sp] vm region: commit failed\n");
        return;
    }
    size_t rom_size = recomp::get_rom().size();
    if (rom_offset >= rom_size) {
        return;
    }
    if (rom_offset + bytes > rom_size) {
        bytes = (uint32_t)(rom_size - rom_offset);
    }
    recomp::do_rom_read(rdram, (gpr)(int32_t)vaddr, 0x10000000u + rom_offset, bytes);
}

// Debug events from [[patches.hook]] text. The first 40 calls per label print at once.
// Every call also goes into a ring of the last 600 events, which the SP_DUMP_AT thread
// dump prints with timestamps (sp::dump_debug_ring). Use that to see what led to a hang.
namespace {
    struct DebugEvent {
        uint32_t ms;
        const char* label;
        uint32_t a, b, c;
    };
    std::mutex debug_mutex;
    std::vector<DebugEvent> debug_ring(4000);
    size_t debug_ring_next = 0;
    size_t debug_ring_count = 0;
    const auto debug_start = std::chrono::steady_clock::now();

    // Caller holds debug_mutex.
    void write_debug_ring(FILE* out) {
        size_t n = std::min(debug_ring_count, debug_ring.size());
        fprintf(out, "[ring] last %zu of %zu debug events\n", n, debug_ring_count);
        for (size_t i = 0; i < n; i++) {
            const DebugEvent& e = debug_ring[(debug_ring_next + debug_ring.size() - n + i) % debug_ring.size()];
            fprintf(out, "[ring] %7u ms %s: %08X %08X %08X\n", e.ms, e.label, e.a, e.b, e.c);
        }
    }
}

extern "C" void sp_debug3(const char* label, uint32_t a, uint32_t b, uint32_t c) {
    static std::unordered_map<std::string, int> counts;
    static const bool trace = std::getenv("SP_TRACE") != nullptr;
    std::lock_guard lock{ debug_mutex };
    uint32_t ms = (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - debug_start).count();
    debug_ring[debug_ring_next] = { ms, label, a, b, c };
    debug_ring_next = (debug_ring_next + 1) % debug_ring.size();
    debug_ring_count++;
    if (trace && counts[label]++ < 40) { // the map lookup allocates, so only when tracing
        fprintf(stderr, "[sp] %s: %08X %08X %08X\n", label, a, b, c);
    }

    // SP_RING_DUMP=ms: write the ring to ring.log once, that long after start.
    static const uint32_t ring_dump_at = std::getenv("SP_RING_DUMP") ? (uint32_t)std::atoi(std::getenv("SP_RING_DUMP")) : 0;
    static bool ring_dumped = false;
    if (ring_dump_at != 0 && !ring_dumped && ms >= ring_dump_at) {
        ring_dumped = true;
        if (FILE* out = std::fopen("ring.log", "w")) {
            write_debug_ring(out);
            std::fclose(out);
        }
    }

    // SP_RAM_DUMP=ms,ms,...: write the first 2 MB of RDRAM to ram_<ms>.bin at each time.
    // Used to find game state variables by comparing dumps (tools/ramdiff.py).
    static std::vector<uint32_t> ram_dump_times = [] {
        std::vector<uint32_t> times;
        if (const char* env = std::getenv("SP_RAM_DUMP")) {
            for (const char* p = env; *p != 0;) {
                char* end = nullptr;
                times.push_back((uint32_t)std::strtoul(p, &end, 10));
                p = *end == ',' ? end + 1 : end;
                if (end == p && *p != 0) {
                    break;
                }
            }
        }
        return times;
    }();
    static size_t ram_dump_next = 0;
    if (ram_dump_next < ram_dump_times.size() && ms >= ram_dump_times[ram_dump_next] && sp::rdram_base != nullptr) {
        std::string name = "ram_" + std::to_string(ram_dump_times[ram_dump_next++]) + ".bin";
        if (FILE* out = std::fopen(name.c_str(), "wb")) {
            std::fwrite(sp::rdram_base, 1, 0x200000, out);
            std::fclose(out);
        }
    }

    // Stall detector: the main loop gets message type 2 for every finished frame.
    // One second of retraces without one means the frame pipeline has stalled.
    // Write the ring to stall.log once, so the events before the stall are kept.
    static uint32_t last_frame_ms = 0;
    static bool stall_written = false;
    if (std::strcmp(label, "main msg type") == 0) {
        if (a == 2 || sp::stall_reset.exchange(false)) {
            last_frame_ms = ms;
        }
        else if (!stall_written && last_frame_ms != 0 && ms - last_frame_ms > 1000) {
            stall_written = true;
            fprintf(stderr, "[sp] frame pipeline stalled at %u ms, events written to stall.log\n", last_frame_ms);
            if (FILE* out = std::fopen("stall.log", "w")) {
                write_debug_ring(out);
                std::fclose(out);
            }
        }
    }
}

void sp::dump_debug_ring() {
    std::lock_guard lock{ debug_mutex };
    write_debug_ring(stderr);
}

// ---------------------------------------------------------------------------
// FPU mode. The game is a GCC -mips3 build: it uses all 32 FPU registers as
// independent values (Status.FR = 1, set by IPL3 on hardware). The runtime
// starts every thread context in FR = 0 mode, so switch each one over.
// ---------------------------------------------------------------------------
void sp::enable_fr_mode(uint8_t*, recomp_context* ctx) {
    ctx->f_odd = &ctx->f1.u32l;
    ctx->mips3_float_mode = true;
}

// ---------------------------------------------------------------------------
// SP task start, with a debug event. Same as librecomp's osSpTaskStartGo.
// ---------------------------------------------------------------------------
std::atomic<uint32_t> sp::gfx_tasks{ 0 };

extern "C" void osSpTaskStartGo_sp(uint8_t* rdram, recomp_context* ctx) {
    OSTask* task = TO_PTR(OSTask, ctx->r4);
    sp_debug3("task start type/flags/dl", task->t.type, task->t.flags, (uint32_t)task->t.data_ptr);
    if (task->t.type == 1) { // M_GFXTASK: one per game frame
        sp::gfx_tasks.fetch_add(1, std::memory_order_relaxed);
    }
    ultramodern::submit_rsp_task(rdram, ctx->r4);

    // Test aid. SP_LEVEL_END=ms ends the current level once, that many ms after the first
    // RSP task: it calls the game's own level end routine (func_004078AC, player struct in
    // a0), which shows LEVEL COMPLETE and then the save question. Use in gameplay only.
    if (sp::level_end_request.exchange(false)) {
        uint32_t player = (uint32_t)MEM_W(0, (gpr)(int32_t)sp::ram::player_pointer);
        if (player != 0) {
            recomp_context saved = *ctx;
            ctx->r4 = (gpr)(int32_t)player;
            SP_FUNC_LEVEL_END(rdram, ctx);
            *ctx = saved;
        }
    }
    static const long long level_end_ms = std::getenv("SP_LEVEL_END") ? std::atoll(std::getenv("SP_LEVEL_END")) : 0;
    if (level_end_ms > 0) {
        static const auto first = std::chrono::steady_clock::now();
        static bool done = false;
        long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - first).count();
        uint32_t player = (uint32_t)MEM_W(0, (gpr)(int32_t)sp::ram::player_pointer);
        if (!done && now >= level_end_ms && player != 0) {
            done = true;
            recomp_context saved = *ctx;
            ctx->r4 = (gpr)(int32_t)player;
            SP_FUNC_LEVEL_END(rdram, ctx);
            *ctx = saved;
            fprintf(stderr, "[sp] level end forced at %lld ms, player %08X\n", now, player);
        }
    }
}

// Widescreen culling. 0 = picture is 4:3 (no change). Written by the window thread.
std::atomic<float> sp::window_aspect{ 0.0f };
std::atomic_bool sp::native60{ false };
std::atomic_bool sp::level_end_request{ false };
std::atomic_bool sp::stall_reset{ false };

// Native 60 (from the 60 FPS prototype, rea\south-park-prototype probe.h, owner-tested 2026-12-20/21). Each main-loop
// pass the game sets its retraces per update (at least 2, more under load) and makes its step 0.25 a retrace. In story
// play this sets 1 retrace, so the game updates every retrace (60 a second) with a quarter step. A step that the
// game's elapsed-time branch set (not 0.25 x retraces) is left alone. Menus, pause, cutscenes, multiplayer and the
// other modes keep 30.
#ifdef SP_TEST_AIDS
// SP_TRACE_STEP=file (test aid): one line per game update in play: time (us), graphics tasks, step of the update before,
// weapon animation, player x y z yaw, speed, weapon phase, state, buttons, paused, episode, stage, weapon, its ammo.
static float used_step = 0.0f;   // of the update before
static void trace_step(uint8_t* rdram) {
    static FILE* out = std::getenv("SP_TRACE_STEP") != nullptr ? fopen(std::getenv("SP_TRACE_STEP"), "w") : nullptr;
    auto word = [rdram](uint32_t address) { return *reinterpret_cast<uint32_t*>(rdram + (address & 0x7FFFFF)); };
    auto real = [&](uint32_t address) { const uint32_t bits = word(address); float value; std::memcpy(&value, &bits, 4); return value; };
    const uint32_t player = word(sp::ram::player_pointer);
    if (out == nullptr || word(sp::ram::mode) != 13 || player < 0x80000000u || player >= 0x807FF000u) {
        return;
    }
    static const auto start = std::chrono::steady_clock::now();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    fprintf(out, "%lld,%u,%.4f,%d,%.3f,%.3f,%.3f,%.5f,%.4f,%.4f,%u,%X,%u,%u,%u,%u,%u\n", (long long)us, sp::gfx_tasks.load(), used_step,
        (int)(word(player + 0x464) >> 16), real(player + 4), real(player + 8), real(player + 12), real(player + 0x70), real(player + 0xB20),
        real(player + 0x460), word(player + 0xAAC) >> 16, word(player + 0xB0C), word(sp::ram::paused), word(sp::ram::episode), word(sp::ram::stage),
        word(player + 0xAA8) >> 16, word(player + 0xA88 + 4 * ((word(player + 0xAA8) >> 16) & 15)));
}
#endif

extern "C" void sp_native60_frame(uint8_t* rdram) {
#ifdef SP_TEST_AIDS
    trace_step(rdram);
    struct Keep {
        uint8_t* rdram;
        ~Keep() { std::memcpy(&used_step, rdram + sp::ram::step, 4); }
    } keep{ rdram };
#endif
    if (!sp::native60.load(std::memory_order_relaxed)) {
        return;
    }
    auto word = [rdram](uint32_t address) -> uint32_t& { return *reinterpret_cast<uint32_t*>(rdram + (address & 0x7FFFFF)); };
    auto half = [rdram](uint32_t address) { return *reinterpret_cast<uint16_t*>(rdram + ((address ^ 2) & 0x7FFFFF)); };
    auto real = [&](uint32_t address) { float value; std::memcpy(&value, &word(address), 4); return value; };
    auto set_real = [&](uint32_t address, float value) { std::memcpy(&word(address), &value, 4); };
    namespace ram = sp::ram;
    const bool story = word(ram::mode) == 13 && word(ram::cutscene) == 0 && word(ram::paused) == 0 && word(ram::menu_depth) == 0 &&
        word(ram::episode) >= 1 && word(ram::episode) <= 5 && word(ram::stage) >= 1 && word(ram::stage) <= 4;
    if (!story) {
        return;
    }
    const uint32_t stock = word(ram::retraces);
    word(ram::retraces) = 1;
    if (real(ram::step) == 0.25f * static_cast<float>(stock)) {
        set_real(ram::step, 0.25f);
    }

    // A looping weapon animation starts again at the first update past its end, so shorter steps start it sooner
    // (throws 433 ms apart at 30, 417 at 60; dodgeball 500 and 483). Stock restarts on a half step:
    // hold the first step of the new round until then. Only for a restart of the same animation: a change to another one
    // (weapon 7, wind-up to fire) can have a shot at its first frame, which a hold would fire twice.
    static uint32_t previous_player = 0, previous_animation = 0;
    static float previous_phase = 0.0f;
    static int hold = 0;
    const uint32_t player = word(ram::player_pointer);
    if (player < 0x80000000u || player >= 0x807FF000u) {
        return;
    }
    const float step = real(ram::step);
    const float phase = real(player + 0x460);
    const uint32_t animation = half(player + 0x440) << 16 | half(player + 0x464);   // weapon model, its animation
    if (player != previous_player || animation != previous_animation || step != 0.25f) {
        hold = 0;
    }
    else if (phase == step && previous_phase > 1.0f) {
        hold = static_cast<int>((std::ceil(previous_phase * 2.0f) * 0.5f - previous_phase) / step);
    }
    previous_player = player;
    previous_animation = animation;
    previous_phase = phase;
    if (hold > 0 && phase == step) {
        set_real(player + 0x460, 1e-9f);   // not 0: the sounds and effects of frame 0 would start twice
        --hold;
    }
}

// Jump height. While the jump button is held (up to 200 ms) the game sets the upward speed again at each update, and
// each update then loses half a step of gravity on the way: 52.3 units high at 30, 59.6 at 60. These
// hooks take off what a 30 update would lose, per step while held and once at the release; free fall is exact.
// 0.28232 = gravity / (2 x jump speed), from the measured heights at 30, 60 and 120.
static float jump_speed = 0.0f;
static float jump_loss(uint8_t* rdram) {
    float step;
    std::memcpy(&step, rdram + sp::ram::step, 4);
    return sp::native60.load(std::memory_order_relaxed) && step > 0.0f && step < 0.5f ? jump_speed * 0.28232f * (0.5f - step) : 0.0f;
}
extern "C" void sp_jump_hold(uint8_t* rdram, recomp_context* ctx) {   // f0: the speed about to be stored
    jump_speed = ctx->f0.fl;
    ctx->f0.fl -= jump_loss(rdram);
}
extern "C" void sp_jump_release(uint8_t* rdram, recomp_context* ctx) {   // s1: the player's body, speed at +0x1C
    const uint32_t bits = (uint32_t)MEM_W(0x1C, ctx->r17);
    float speed;
    std::memcpy(&speed, &bits, 4);
    speed -= jump_loss(rdram);
    int32_t out;
    std::memcpy(&out, &speed, 4);
    MEM_W(0x1C, ctx->r17) = out;
}

// Hook in the camera set-up, func_0025B68C at 0x0025C160. There f21 = fovy (degrees) * aspect
// and f22 = pi / 360, and the game is about to make f21 the half horizontal angle of its
// culling frustum. RT64 widens the picture past 4:3 on its own, so the game would cull
// what is now on screen. Widen the half angle by the same ratio, plus a 4 % margin.
extern "C" void sp_widen_cull(recomp_context* ctx) {
    float aspect = sp::window_aspect.load(std::memory_order_relaxed);
    float widen = aspect / (4.0f / 3.0f);
    if (widen <= 1.001f) {
        return;
    }
    float to_radians = ctx->f22.fl;
    float half = ctx->f21.fl * to_radians;
    if (!(half > 0.01f && half < 1.5f) || !(to_radians > 0.0f)) {
        return;
    }
    // Test aid: SP_CULL_EXTRA_DEG=n adds n degrees to the half angle (read once).
    static const float extra = [] {
        const char* v = std::getenv("SP_CULL_EXTRA_DEG");
        return v != nullptr ? static_cast<float>(std::atof(v)) * 3.14159265f / 180.0f : 0.0f;
    }();
    float wide = std::atan(std::tan(half) * widen) * 1.04f + extra;
    wide = std::min(wide, 1.48f); // under 85 degrees: the frustum corners use 1 / cos
    ctx->f21.fl = wide / to_radians;
}
