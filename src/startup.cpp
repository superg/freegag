#include "startup.h"
#include <SDL3/SDL.h>
#define SDL_MAIN_NOIMPL
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "game_host.h"
#include "host_events.h"
#include "runtime_internal.h"

namespace freegag
{
struct StartupOptions
{
    const char *cdf_path{};
    bool autorun{};
    bool gagboy{};
};

bool parse_startup_options(int argc, char *argv[], StartupOptions *options)
{
    if(options == nullptr)
        return false;
    *options = {};
    if(argv == nullptr)
        return true;

    for(int index = 1; index < argc; ++index)
    {
        if(argv[index] == nullptr)
            continue;
        if(std::strcmp(argv[index], "--cdf") == 0)
        {
            if(options->cdf_path != nullptr)
            {
                std::fputs("GAG: --cdf may only be specified once.\n", stderr);
                return false;
            }
            if(index + 1 >= argc || argv[index + 1] == nullptr || argv[index + 1][0] == '\0' || std::strcmp(argv[index + 1], "--autorun") == 0 || std::strcmp(argv[index + 1], "--gagboy") == 0
                || std::strcmp(argv[index + 1], "--cdf") == 0)
            {
                std::fputs("GAG: --cdf requires a path.\n", stderr);
                return false;
            }
            options->cdf_path = argv[++index];
        }
        else if(std::strcmp(argv[index], "--autorun") == 0)
            options->autorun = true;
        else if(std::strcmp(argv[index], "--gagboy") == 0)
            options->gagboy = true;
    }
    if(options->autorun && options->gagboy)
    {
        std::fputs("GAG: --autorun and --gagboy cannot be used together.\n", stderr);
        return false;
    }
    return true;
}

uint32_t translate_sdl_keycode(SDL_Keycode key)
{
    if(key >= SDLK_A && key <= SDLK_Z)
        return static_cast<uint32_t>('A' + key - SDLK_A);
    if(key >= SDLK_0 && key <= SDLK_9)
        return static_cast<uint32_t>('0' + key - SDLK_0);
    switch(key)
    {
    case SDLK_BACKSPACE:
        return 0x08;
    case SDLK_TAB:
        return 0x09;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        return 0x0d;
    case SDLK_ESCAPE:
        return 0x1b;
    case SDLK_SPACE:
        return 0x20;
    case SDLK_PAGEUP:
        return 0x21;
    case SDLK_PAGEDOWN:
        return 0x22;
    case SDLK_END:
        return 0x23;
    case SDLK_HOME:
        return 0x24;
    case SDLK_LEFT:
        return 0x25;
    case SDLK_UP:
        return 0x26;
    case SDLK_RIGHT:
        return 0x27;
    case SDLK_DOWN:
        return 0x28;
    case SDLK_INSERT:
        return 0x2d;
    case SDLK_DELETE:
        return 0x2e;
    default:
        return static_cast<uint32_t>(key);
    }
}

RuntimeMouseButton translate_sdl_mouse_button(uint8_t button)
{
    if(button == SDL_BUTTON_LEFT)
        return RuntimeMouseButton::LEFT;
    if(button == SDL_BUTTON_MIDDLE)
        return RuntimeMouseButton::MIDDLE;
    if(button == SDL_BUTTON_RIGHT)
        return RuntimeMouseButton::RIGHT;
    return RuntimeMouseButton::NONE;
}

bool prepare_current_runtime_pointer_input(ApplicationState *state, RuntimeInputEvent *input)
{
    if(input == nullptr || !get_sdl_presenter_mouse_position(&input->x, &input->y))
        return false;
    const bool inside = input->x >= 0 && input->y >= 0 && input->x < runtime_game_host_context.width && input->y < runtime_game_host_context.height;
    input->type = inside ? RuntimeInputType::POINTER_MOVE : RuntimeInputType::POINTER_LEAVE;
    set_game_cursor_active(state, inside ? 0 : 1);
    return true;
}

void dispatch_sdl_runtime_input(ApplicationState *state, const SDL_Event &source_event)
{
    if((source_event.type == SDL_EVENT_KEY_DOWN || source_event.type == SDL_EVENT_KEY_UP || source_event.type == SDL_EVENT_TEXT_EDITING || source_event.type == SDL_EVENT_TEXT_INPUT)
        && should_discard_runtime_keyboard_input(source_event.common.timestamp))
        return;
    SDL_Event event = source_event;
    convert_sdl_presenter_event(&event);
    RuntimeInputEvent input;
    if(event.type == SDL_EVENT_MOUSE_MOTION)
    {
        input.x = static_cast<int32_t>(event.motion.x);
        input.y = static_cast<int32_t>(event.motion.y);
        const bool inside = input.x >= 0 && input.y >= 0 && input.x < runtime_game_host_context.width && input.y < runtime_game_host_context.height;
        input.type = inside ? RuntimeInputType::POINTER_MOVE : RuntimeInputType::POINTER_LEAVE;
        set_game_cursor_active(state, inside ? 0 : 1);
    }
    else if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        input.type = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? RuntimeInputType::BUTTON_DOWN : RuntimeInputType::BUTTON_UP;
        input.button = translate_sdl_mouse_button(event.button.button);
        input.x = static_cast<int32_t>(event.button.x);
        input.y = static_cast<int32_t>(event.button.y);
        if(input.x < 0 || input.y < 0 || input.x >= runtime_game_host_context.width || input.y >= runtime_game_host_context.height)
            return;
        set_game_cursor_active(state, 0);
        if(input.button == RuntimeMouseButton::LEFT && input.type == RuntimeInputType::BUTTON_DOWN)
            desktop_fullscreen_toggle_latched = false;
    }
    else if(event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
    {
        input.type = RuntimeInputType::POINTER_LEAVE;
        set_game_cursor_active(state, 1);
    }
    else if(event.type == SDL_EVENT_WINDOW_MOUSE_ENTER)
    {
        if(!prepare_current_runtime_pointer_input(state, &input))
            return;
    }
    else if(event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
    {
        input.type = event.type == SDL_EVENT_KEY_DOWN ? RuntimeInputType::KEY_DOWN : RuntimeInputType::KEY_UP;
        input.key = translate_sdl_keycode(event.key.key);
        input.repeat = event.key.repeat;
    }
    else if(event.type == SDL_EVENT_TEXT_INPUT)
    {
        input.type = RuntimeInputType::TEXT;
        input.text = event.text.text == nullptr ? "" : event.text.text;
    }
    else
    {
        return;
    }
    handle_runtime_input_event(input);
}

SDL_AppResult startup_result(ApplicationState *state)
{
    if(state == nullptr)
        return SDL_APP_FAILURE;
    return state->shutdown_complete ? SDL_APP_SUCCESS : SDL_APP_CONTINUE;
}

SDL_AppResult SDLCALL initialize_startup_callbacks(void **appstate, int argc, char *argv[])
{
    StartupOptions options;
    if(!parse_startup_options(argc, argv, &options))
        return SDL_APP_FAILURE;

    ApplicationState *state = initialize_gag_application(640, 480, options.cdf_path);
    if(state == nullptr)
        return SDL_APP_FAILURE;

    if(options.autorun)
    {
        state->autorun_mode = true;
        copy_string(state->startup_config, "AUTORUN.CFG");
    }
    else if(options.gagboy)
        copy_string(state->startup_config, "GAGBOY.CFG");

    graphics_host_flags |= RUNTIME_HOST_COMMAND_STOP_REQUESTED;
    use_portable_runtime_input(true);
    *appstate = state;
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDLCALL iterate_startup_callbacks(void *appstate)
{
    auto *state = static_cast<ApplicationState *>(appstate);
    service_sdl_presenter();
    finish_runtime_keyboard_input_drain();
    return startup_result(state);
}

SDL_AppResult SDLCALL dispatch_startup_event(void *appstate, SDL_Event *event)
{
    auto *state = static_cast<ApplicationState *>(appstate);
    if(state == nullptr || event == nullptr)
        return SDL_APP_FAILURE;

    if(event->type == application_host_event_type())
        drain_host_events();
    else if(event->type == SDL_EVENT_QUIT || event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        dispatch_application_action(state, ApplicationAction::EXIT);
    else if(event->type == SDL_EVENT_WINDOW_MINIMIZED)
        graphics_host_flags |= RUNTIME_HOST_PAUSED;
    else if(event->type == SDL_EVENT_WINDOW_RESTORED)
        graphics_host_flags &= ~RUNTIME_HOST_PAUSED;
    else if(event->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || event->type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN)
        complete_sdl_presenter_fullscreen_transition(event->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN);
    else if(event->type == SDL_EVENT_WINDOW_RESIZED || event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        request_sdl_presenter_repaint();
        RuntimeInputEvent input;
        if(prepare_current_runtime_pointer_input(state, &input))
            handle_runtime_input_event(input);
    }
    else if(event->type == SDL_EVENT_WINDOW_EXPOSED)
        request_sdl_presenter_repaint();
    else
        dispatch_sdl_runtime_input(state, *event);
    return startup_result(state);
}

void SDLCALL shutdown_startup_callbacks(void *appstate, SDL_AppResult)
{
    auto *state = static_cast<ApplicationState *>(appstate);
    if(state == nullptr)
        return;
    use_portable_runtime_input(false);
    if((state->flags & APPLICATION_FATAL_ERROR) != 0)
    {
        SDL_ShowCursor();
        std::fputs("GAG: Internal application error...\n\nMake sure your CD disk is inserted into the drive\nis clean enough and not scratched!\n", stderr);
    }
    delete state;
}

int run_startup(int argc, char *argv[])
{
#if defined(SDL_PLATFORM_LINUX)
    // Wayland does not expose top-level window coordinates, so SDL can only report the display origin there. Prefer X11 when XWayland is available so framed window positions can be restored, while
    // retaining Wayland as a fallback and allowing SDL_VIDEO_DRIVER to override this default.
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11,wayland", SDL_HINT_DEFAULT);
#endif
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "waitevent");
    return SDL_EnterAppMainCallbacks(argc, argv, initialize_startup_callbacks, iterate_startup_callbacks, dispatch_startup_event, shutdown_startup_callbacks);
}


} // namespace freegag
