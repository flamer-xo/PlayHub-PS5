// Foreground-only Trofy host. GPL-3.0-or-later.
// Display/input/render lifecycle adapted from PS5 React by half144 and contributors.
// All resource owners are scoped to this title. No file, network or payload APIs.
#include "app_config.hpp"
#include "platform/ps5/display_egl.hpp"
#include "platform/ps5/pad.hpp"
#include "platform/ps5/system.hpp"
#include "core/input.hpp"
#include "damage_tracker.hpp"
#include "gl_presenter.hpp"
#include "host_api.hpp"
#include "actions.hpp"
#include "js_heap.hpp"
#include "collector.hpp"
#include "startup_artwork.hpp"
#include "demand_artwork.hpp"
#include "feedback.hpp"
#include "trigger_repeat.hpp"
#include "square_press.hpp"
#include "persistent_store.hpp"
#include <algorithm>
#include <span>
#include <iterator>
#include <pthread.h>
void trofy_stop_web_launch();
bool trofy_home_ready();
void trofy_platform_tick(double elapsed_ms);
extern "C" {
#include "er_runtime.h"
#include "er_scene.h"
#include "native_renderer.h"
void er_force_full_repaint(void);
#include "software_backend.h"
void er_register_assets(void);
extern const char proof_bundle[];
extern const unsigned long proof_bundle_length;
}
#include "media_display.hpp"
namespace {
void log(const char* line) { hui::sys::log("[TROFY] %s", line); }
bool dispatch(const char* action) {
    JSContext* ctx = er_runtime_context();
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn = JS_GetPropertyStr(ctx, global, "__ps5ReactDispatch");
    JSValue arg = JS_NewString(ctx, action);
    JSValue result = JS_Call(ctx, fn, global, 1, &arg);
    bool ok = !JS_IsException(result);
    if (!ok) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, result); JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, fn); JS_FreeValue(ctx, global);
    return ok;
}
const char* direction(hui::Direction value) {
    switch (value) {
        case hui::Direction::up: return "up";
        case hui::Direction::down: return "down";
        case hui::Direction::left: return "left";
        case hui::Direction::right: return "right";
        default: return nullptr;
    }
}
constexpr std::pair<hui::Action, const char*> actions[] = {
    {hui::Action::confirm,"confirm"}, {hui::Action::back,"back"},
    {hui::Action::page_prev,"l1"}, {hui::Action::page_next,"r1"},
    {hui::Action::north,"triangle"},
    {hui::Action::touch,"touchpad"},
};
bool run() {
    hui::ps5::Display display;
    hui::ps5::Pad pad;
    GlPresenter presenter;
    trofy::MediaDisplay media;
    hui::InputTracker tracker;
    TrofyTriggerRepeat left_trigger,right_trigger;
    TrofySquarePress square_press;
    unsigned square_focus=0;
    int square_progress=-1;
    hui::PadSample samples[64];
    bool runtime = false, software = false;
    bool ok = display.open(3840,2160) || display.open(1920,1080);
    const trofy::UiViewport viewport{display.width(),display.height()};
    // The first successful swap is the same artwork as the OS, without
    // animation at t=0. The platform wrapper releases the splash shim here.
    if(ok)ok=media.init(display.width(),display.height())&&display.swap();
    if(ok)trofy::read_active_mode(display.width(),display.height());
    if(ok)hui::sys::hide_splash_screen();
    if (ok) ok = presenter.init(PS5_REACT_WIDTH, PS5_REACT_HEIGHT);
    if (ok) {
        software = er_software_backend_init(PS5_REACT_WIDTH, PS5_REACT_HEIGHT);
        ok = software && damage_tracker_install(PS5_REACT_WIDTH, PS5_REACT_HEIGHT);
    }
    if (ok) ok = pad.open();
    if (ok) trofy_feedback_start(&pad);
    bool loaded=false;
    auto initialize=[&]{
        ErRuntimeConfig config{};
        config.screen_width = PS5_REACT_WIDTH; config.screen_height = PS5_REACT_HEIGHT;
        config.screen_scale = 1;
        config.log = log;
        config.max_stack_size = 1024 * 1024;
        config.memory_limit = 24 * 1024 * 1024 - 4096;
        config.malloc_functions = js_heap_functions();
        config.install_host_globals = ps5_react_install_host_api;
        if(!er_runtime_init(&config))return;
        runtime=true;
        trofy::MediaDisplay::install(er_runtime_context());
        er_register_assets();
        loaded = er_runtime_load_source(proof_bundle, proof_bundle_length, "trofy.bundle.js");
    };
    // GL remains on this thread. Hand QuickJS over exactly once, after
    // initialization joins, and reset its stack guard for the render stack.
    if(ok){
        struct InitJob {decltype(initialize)& load;std::atomic<bool> done{false};} job{initialize};
        auto entry=[](void* p)->void*{
            auto& work=*static_cast<InitJob*>(p);
            work.load();work.done.store(true);return nullptr;
        };
        pthread_t loader{};
        pthread_attr_t attr;
        bool spawned=false;
        if(!pthread_attr_init(&attr)){
            spawned=!pthread_attr_setstacksize(&attr,4*1024*1024)&&!pthread_create(&loader,&attr,entry,&job);
            pthread_attr_destroy(&attr);
        }
        if(spawned){
            while(ok&&!job.done.load()){media.animateBoot();ok=display.swap();}
            pthread_join(loader,nullptr);
            if(runtime)JS_UpdateStackTop(JS_GetRuntime(er_runtime_context()));
        }else initialize();
        ok=ok&&loaded;
    }
    std::int64_t previous=hui::sys::monotonic_us();
    GcScheduler gc(hui::sys::monotonic_us);
    bool videoLast=false;
    while (ok) {
        bool dispatched=false;
        auto send=[&](const char* action){
            dispatched=true;
            return dispatch(action);
        };
        const std::int64_t now = hui::sys::monotonic_us();
        if (now <= 0) break;
        const auto count = pad.read(samples);
        const auto input = tracker.update(std::span<const hui::PadSample>(samples,count),now);
#ifdef TROFY_LOCAL_READER
        if(input.focus_lost&&input.connected)trofy::interrupt_reader_sessions();
#endif
        trofy_feedback_tick(input.connected&&!input.focus_lost,static_cast<double>(now-previous)/1000000.0);
        if (input.is_pressed(hui::Action::menu)) break;
        if (const char* dir = direction(input.nav)) { gc.input(now); ok = send(dir); }
        for (const auto& [button, action] : actions)
            if (ok && input.is_pressed(button)) { gc.input(now); ok = send(action); }
        const bool usable=input.connected&&!input.focus_lost;
        const bool square_enabled=trofy_square_hold_enabled();
        bool square_usable=usable&&square_enabled&&input.nav==hui::Direction::none;
        for(const auto& [button,action]:actions){(void)action;if(input.is_pressed(button))square_usable=false;}
        if(input.is_pressed(hui::Action::jump_prev)||input.is_pressed(hui::Action::jump_next))square_usable=false;
        const auto focus_generation=trofy_square_focus_generation();
        if(square_focus!=focus_generation)square_press={};
        square_focus=focus_generation;
        auto square_event=square_press.step(input.is_held(hui::Action::west),input.is_pressed(hui::Action::west),square_usable,now);
        const float progress=square_press.active&&!square_press.fired
            ?std::clamp(static_cast<float>(now-square_press.since)/TrofySquarePress::hold_us,.01f,1.0f):0;
        trofy_square_hold_feedback(progress);
        const auto square_elapsed=now-square_press.since;
        const int visible_progress=progress>0&&square_elapsed>=TrofySquarePress::progress_delay_us
            ?static_cast<int>((square_elapsed-TrofySquarePress::progress_delay_us)*20/(TrofySquarePress::hold_us-TrofySquarePress::progress_delay_us))*5:-1;
        if(ok&&visible_progress!=square_progress){
            const auto action=visible_progress<0?std::string("square-cancel"):"square-progress-"+std::to_string(visible_progress);
            ok=send(action.c_str());
            square_progress=visible_progress;
        }
        if(ok&&input.is_pressed(hui::Action::west)&&!square_enabled){gc.input(now);ok=send("square");}
        if(ok&&square_event!=TrofySquarePress::none){gc.input(now);ok=send(square_event==TrofySquarePress::hold?"square-hold":"square");}
        const bool l=left_trigger.step(input.is_held(hui::Action::jump_prev),input.is_pressed(hui::Action::jump_prev),usable,now);
        const bool r=right_trigger.step(input.is_held(hui::Action::jump_next),input.is_pressed(hui::Action::jump_next),usable,now);
        if(ok&&l!=r){gc.input(now);ok=send(r?"r2":"l2");}
        if (!ok) break;
        const auto elapsed=std::clamp<std::int64_t>((now-previous)/1000,0,50);
        // Keep foreground-user checks and native events live even when
        // QuickJS, software rasterization and the UI presenter are idle.
        trofy_platform_tick(elapsed);
        const bool playing=media.playingVideo();
        const bool dirty=playing && media.refreshHud(dispatched,now);
        const bool pump=!playing || dispatched || dirty;
        const auto uiStart=hui::sys::monotonic_us();
        if(pump){
            if(!playing){
                trofy_artwork_tick();
                trofy::store_tick();
            }
            er_runtime_pump();
            ok=ps5_react_frame(er_runtime_context(),static_cast<double>(elapsed));
            if(!playing || dirty){
                if(trofy_take_text_repaint() || (!playing && videoLast))er_force_full_repaint();
                er_commit();
            }
            if (!ok || *er_runtime_last_error()) { ok=false; break; }
        }
        if(playing){
            if(dirty)media.cacheHud(er_software_framebuffer());
            media.drawVideo(dirty ? (hui::sys::monotonic_us()-uiStart)/1000.0 : 0);
        }else{
            ok=presenter.draw(er_software_framebuffer(),damage_tracker_rects(),damage_tracker_moves(),
                              viewport.x(viewport.width),viewport.y(viewport.height));
            if(ok)media.draw(trofy_home_ready());
        }
        damage_tracker_clear();
        ok = ok && display.swap();
        if(pump){
            (void)gc.frame(JS_GetRuntime(er_runtime_context()),now);
            embedded_renderer_tick(static_cast<std::uint32_t>(elapsed));
        }
        if(playing)media.recordLoop((hui::sys::monotonic_us()-now)/1000.0);
        videoLast=playing;
        previous = now;
        if (ps5_react_exit_requested()) break;
        // EGL swap interval 1 on the 60 Hz display is the frame clock.
    }
#ifdef TROFY_LOCAL_READER
    trofy::interrupt_reader_sessions();
#endif
    media.release();
    trofy_stop_web_launch();
    trofy::stop_collection();
    trofy_feedback_stop();
    trofy_stop_artwork();
    trofy::store_stop();
    if (runtime) er_runtime_shutdown();
    trofy_release_artwork();
    trofy_release_startup_artwork();
    if (software) er_software_backend_destroy();
    pad.close(); presenter.release(); display.close();
    return ok;
}
void* render(void*) { (void)run(); hui::sys::quit(); return nullptr; }
}
int main() {
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) { hui::sys::quit(); return 1; }
    int result = pthread_attr_setstacksize(&attributes, 4 * 1024 * 1024);
    pthread_t thread;
    if (!result) result = pthread_create(&thread,&attributes,render,nullptr);
    pthread_attr_destroy(&attributes);
    if (!result) pthread_join(thread,nullptr);
    hui::sys::quit();
    return result;
}
