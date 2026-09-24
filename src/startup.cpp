#include "startup.h"
#include <SDL3/SDL.h>
#define SDL_MAIN_NOIMPL
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include "game_host.h"
#include "host_events.h"
#include "portable_path.h"
#include "runtime_internal.h"



namespace freegag
{

ApplicationState application_state{};

struct Arguments
{
    enum class StartupMode
    {
        NORMAL,
        AUTORUN,
        GAGBOY
    };

    std::string cdf_path;
    StartupMode startup_mode{};

    void PrintUsage(std::ostream &os)
    {
        os << "Usage: freegag [options]\n";
        os << "\nOptions:\n";
        os << "  --cdf <path>, --cdf=<path>  use the specified CDF archive\n";
        os << "  --autorun                   start the original autorun frontend\n";
        os << "  --gagboy                    start GAGBoy directly\n";
        os << "  --help, -h                  print usage\n";
    }

    bool ParseArguments(int argc, char *argv[])
    {
        bool help = false;
        std::string *s_value = nullptr;

        for(int i = 1; i < argc; ++i)
        {
            std::string arg(argv[i]);
            const size_t value_position = arg.find('=');
            const std::string key = arg.substr(0, value_position);
            const bool value_pending = s_value != nullptr;

            if(key == "--help" || key == "-h")
                help = true;
            else if(key == "--autorun")
                startup_mode = StartupMode::AUTORUN;
            else if(key == "--gagboy")
                startup_mode = StartupMode::GAGBOY;
            else if(key == "--cdf")
                s_value = &cdf_path;
            else if(value_pending)
            {
                *s_value = arg;
                s_value = nullptr;
                continue;
            }
            else
                throw std::invalid_argument(std::format("unexpected argument: {}", arg));

            if(value_pending)
                throw std::invalid_argument("--cdf requires a value");

            if(value_position == std::string::npos)
                arg.clear();
            else
                arg = arg.substr(value_position + 1);

            if(!arg.empty())
            {
                if(s_value == nullptr)
                    throw std::invalid_argument(std::format("{} does not accept a value", key));
                else
                {
                    *s_value = arg;
                    s_value = nullptr;
                }
            }
        }

        if(s_value != nullptr)
            throw std::invalid_argument("--cdf requires a value");

        return help;
    }
};


bool startup_archive_exists(const std::filesystem::path &directory, std::string_view file_name)
{
    std::filesystem::path resolved_path;
    std::error_code error;
    return !directory.empty() && resolve_existing_host_path_case_insensitive(directory / file_name, &resolved_path) && std::filesystem::is_regular_file(resolved_path, error);
}


bool select_startup_archive(std::string &startup_cdf, const std::filesystem::path &directory)
{
    bool selected = false;

    if(startup_cdf.empty())
    {
        for(const std::string_view file_name : { "GARY.CDF", "GAG01.CDF" })
        {
            if(startup_archive_exists(directory, file_name))
            {
                startup_cdf = file_name;
                selected = true;
                break;
            }
        }
    }
    else
        selected = startup_archive_exists(directory, startup_cdf);

    return selected;
}


bool runtime_pointer_inside(int32_t x, int32_t y)
{
    return x >= 0 && y >= 0 && x < runtime_game_host_context.width && y < runtime_game_host_context.height;
}


bool prepare_current_runtime_pointer_input(ApplicationState &state, RuntimeInputEvent &input)
{
    if(!get_sdl_presenter_mouse_position(&input.x, &input.y))
        return false;
    const bool inside = runtime_pointer_inside(input.x, input.y);
    input.type = inside ? RuntimeInputType::POINTER_MOVE : RuntimeInputType::POINTER_LEAVE;
    set_game_cursor_active(&state, inside ? 0 : 1);
    return true;
}


void dispatch_sdl_runtime_input(ApplicationState &state, SDL_Event event)
{
    if((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP || event.type == SDL_EVENT_TEXT_INPUT) && should_discard_runtime_keyboard_input(event.common.timestamp))
        return;
    if((event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) && !convert_sdl_presenter_event(event))
        return;
    RuntimeInputEvent input;
    if(event.type == SDL_EVENT_MOUSE_MOTION)
    {
        input.x = (int32_t)event.motion.x;
        input.y = (int32_t)event.motion.y;
        const bool inside = runtime_pointer_inside(input.x, input.y);
        input.type = inside ? RuntimeInputType::POINTER_MOVE : RuntimeInputType::POINTER_LEAVE;
        set_game_cursor_active(&state, inside ? 0 : 1);
    }
    else if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        input.type = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? RuntimeInputType::BUTTON_DOWN : RuntimeInputType::BUTTON_UP;
        input.button = event.button.button;
        input.x = (int32_t)event.button.x;
        input.y = (int32_t)event.button.y;
        if(!runtime_pointer_inside(input.x, input.y))
            return;
        set_game_cursor_active(&state, 0);
        if(input.button == SDL_BUTTON_LEFT && input.type == RuntimeInputType::BUTTON_DOWN)
            desktop_fullscreen_toggle_latched = false;
    }
    else if(event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
    {
        input.type = RuntimeInputType::POINTER_LEAVE;
        set_game_cursor_active(&state, 1);
    }
    else if(event.type == SDL_EVENT_WINDOW_MOUSE_ENTER)
    {
        if(!prepare_current_runtime_pointer_input(state, input))
            return;
    }
    else if(event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
    {
        input.type = event.type == SDL_EVENT_KEY_DOWN ? RuntimeInputType::KEY_DOWN : RuntimeInputType::KEY_UP;
        input.key = event.key.key;
        input.repeat = event.key.repeat;
    }
    else if(event.type == SDL_EVENT_TEXT_INPUT)
    {
        input.type = RuntimeInputType::TEXT;
        input.text = event.text.text;
    }
    else
    {
        return;
    }
    handle_runtime_input_event(input);
}


SDL_AppResult startup_result(const ApplicationState *state)
{
    if(state == nullptr)
        return SDL_APP_FAILURE;
    if(!state->shutdown_complete)
        return SDL_APP_CONTINUE;

    return (state->flags & APPLICATION_FATAL_ERROR) != 0 ? SDL_APP_FAILURE : SDL_APP_SUCCESS;
}


template<typename... Arguments>
SDL_AppResult invoke_startup_callback(SDL_AppResult (*function)(Arguments...), Arguments... arguments) noexcept
{
    try
    {
        return function(arguments...);
    }
    catch(const std::exception &exception)
    {
        std::cerr << exception.what() << '\n';
        return SDL_APP_FAILURE;
    }
    catch(...)
    {
        std::cerr << "unknown exception\n";
        return SDL_APP_FAILURE;
    }
}


SDL_AppResult initialize_startup(void **appstate, int argc, char *argv[])
{
    *appstate = nullptr;
    Arguments arguments;
    if(bool help = arguments.ParseArguments(argc, argv); help)
    {
        arguments.PrintUsage(std::cout);
        return SDL_APP_SUCCESS;
    }

    std::string game_user_directory = ".";

    std::string game_data_directory;
    std::string startup_cdf;
    {
        const std::filesystem::path cdf_path = normalize_host_path(arguments.cdf_path);

        startup_cdf = cdf_path.filename().generic_string();
        if(!startup_cdf.empty())
            game_data_directory = cdf_path.parent_path().generic_string();

        if(game_data_directory.empty())
        {
            if(select_startup_archive(startup_cdf, "."))
                game_data_directory = ".";
            else
            {
                const char *base_path = SDL_GetBasePath();
                if(base_path == nullptr)
                    throw std::runtime_error(std::format("unable to get application base path: {}", SDL_GetError()));
                game_data_directory = std::filesystem::path(base_path).generic_string();
                select_startup_archive(startup_cdf, game_data_directory);
            }
        }
    }

    if(startup_cdf.empty())
        throw std::runtime_error("unable to find GARY.CDF or GAG01.CDF in the working directory or executable directory");

    std::string startup_script("Start.cfg");
    if(arguments.startup_mode == Arguments::StartupMode::AUTORUN)
        startup_script = "AUTORUN.CFG";
    else if(arguments.startup_mode == Arguments::StartupMode::GAGBOY)
        startup_script = "GAGBOY.CFG";

    *appstate = &application_state;
    initialize_gag_application(application_state, game_user_directory, game_data_directory, startup_cdf, startup_script);
    graphics_host_flags |= RUNTIME_HOST_COMMAND_STOP_REQUESTED;

    return SDL_APP_CONTINUE;
}


SDL_AppResult iterate_startup(void *appstate)
{
    service_sdl_presenter();
    finish_runtime_keyboard_input_drain();

    return startup_result((ApplicationState *)appstate);
}


SDL_AppResult dispatch_startup_event(void *appstate, SDL_Event *event)
{
    auto *state = (ApplicationState *)appstate;
    if(state == nullptr || event == nullptr)
        return SDL_APP_FAILURE;

    if(event->type == state->host_event_type)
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
        if(prepare_current_runtime_pointer_input(*state, input))
            handle_runtime_input_event(input);
    }
    else if(event->type == SDL_EVENT_WINDOW_EXPOSED)
        request_sdl_presenter_repaint();
    else
        dispatch_sdl_runtime_input(*state, *event);

    return startup_result(state);
}


SDL_AppResult shutdown_startup(void *appstate, SDL_AppResult)
{
    if(appstate != nullptr)
        destroy_gag_application(*(ApplicationState *)appstate);

    return SDL_APP_SUCCESS;
}


SDL_AppResult SDLCALL initialize_startup_callback(void **appstate, int argc, char *argv[]) noexcept
{
    return invoke_startup_callback(initialize_startup, appstate, argc, argv);
}


SDL_AppResult SDLCALL iterate_startup_callback(void *appstate) noexcept
{
    return invoke_startup_callback(iterate_startup, appstate);
}


SDL_AppResult SDLCALL dispatch_startup_event_callback(void *appstate, SDL_Event *event) noexcept
{
    return invoke_startup_callback(dispatch_startup_event, appstate, event);
}


void SDLCALL shutdown_startup_callback(void *appstate, SDL_AppResult result) noexcept
{
    (void)invoke_startup_callback(shutdown_startup, appstate, result);
}


int run_startup(int argc, char *argv[])
{
#if defined(SDL_PLATFORM_LINUX)
    // prefer X11 so window positions can be restored while retaining Wayland as a fallback
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11,wayland", SDL_HINT_DEFAULT);
#endif
    // wait for events instead of polling while the application is idle
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "waitevent");

    return SDL_EnterAppMainCallbacks(argc, argv, initialize_startup_callback, iterate_startup_callback, dispatch_startup_event_callback, shutdown_startup_callback);
}

}
