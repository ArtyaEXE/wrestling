#include "front_menu.h"
#include <SDL_gamecontroller.h>
#include <SDL_scancode.h>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>

using namespace wwf;

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main(int argc, char **argv)
{
    CHECK(argc == 4);
    CoreConfig config;
    config.gen_dir = argv[1];
    config.prog_dir = argv[2];
    config.img_dir = argv[3];
    Core core;
    std::string error;
    CHECK(core.init(config, error));
    FrontMenu menu(core);
    const auto prefs = "controls-test-" + std::to_string(std::random_device{}());
    const auto file = prefs + ".controls";
    struct Cleanup {
        std::string path;
        ~Cleanup() { std::error_code ec; std::filesystem::remove(path, ec); }
    } cleanup{file};

    CHECK(menu.open(config.gen_dir, prefs));
    menu.take_sound_commands();
    menu.click(100, 157); // Settings
    menu.click(100, 157); // second click while the doors move
    auto cues = menu.take_sound_commands();
    for (int tick = 0; tick < 20; ++tick) {
        menu.back(); // Esc or Back during either half cannot undo the request
        CHECK(menu.step({}));
        auto next = menu.take_sound_commands();
        cues.insert(cues.end(), next.begin(), next.end());
    }
    // One cursor event from the first click, followed by close, impact and open.
    CHECK((cues == std::vector<int>{1456, 0x00b0, 0x0509, 0x00b0}));
    auto finish_transition = [&] {
        for (int i = 0; i < 20; ++i) if (!menu.step({})) return false;
        return !menu.transitioning();
    };
    menu.click(100, 142); // Controls
    CHECK(finish_transition());
    using KB = KeyboardBindings;
    menu.click(100, 162); // Run
    CHECK(menu.capture_key(SDL_SCANCODE_F7)); // reserved: still waiting
    menu.hover(300, 42); // pointer movement during capture must preserve the action
    CHECK(menu.capture_key(SDL_SCANCODE_UP)); // P2's key: taken from P2 Up, which is left with none
    CHECK(menu.bindings().key(0, KB::Run) == SDL_SCANCODE_UP && menu.bindings().key(1, KB::Up) == 0);
    CHECK(menu.step({}));  // released
    menu.click(100, 162); // Run again
    CHECK(menu.capture_key(SDL_SCANCODE_SPACE));
    CHECK(menu.bindings().key(0, KB::Run) == SDL_SCANCODE_SPACE);
    CHECK(menu.bindings().key(1, KB::Up) == 0);
    std::array<uint8_t, SDL_NUM_SCANCODES> keyboard{};
    keyboard[SDL_SCANCODE_SPACE] = keyboard[SDL_SCANCODE_KP_4] = 1;
    auto in = menu.bindings().sample(keyboard.data());
    CHECK(in.player[0] == (BTN_PUNCH | BTN_KICK) && in.player[1] == BTN_PUNCH);
    CHECK(menu.step(in));
    CHECK(menu.step({}));
    CHECK(!menu.capture_key(SDL_SCANCODE_A)); // newly bound Run did not reopen capture
    menu.click(98, 42);  // P1 gamepad
    CHECK(finish_transition());
    menu.click(98, 42);  // P2 keyboard
    CHECK(finish_transition());
    menu.click(295, 42); // Attacks
    CHECK(finish_transition());
    menu.click(100, 69); // Punch
    CHECK(menu.capture_key(SDL_SCANCODE_ESCAPE));
    CHECK(menu.bindings().key(1, KB::Punch) == SDL_SCANCODE_KP_4);
    menu.click(100, 69);
    CHECK(menu.capture_key(SDL_SCANCODE_K));
    KB saved;
    saved.load(file);
    CHECK(saved.key(0, KB::Run) == SDL_SCANCODE_SPACE && saved.key(1, KB::Punch) == SDL_SCANCODE_K);
    menu.click(100, 215);
    CHECK(menu.bindings().key(1, KB::Punch) == SDL_SCANCODE_K); // confirmation
    menu.click(100, 215);
    saved.load(file);
    CHECK(saved.key(0, KB::Run) == SDL_SCANCODE_B && saved.key(1, KB::Punch) == SDL_SCANCODE_KP_4);
    CHECK(saved.key(1, KB::Up) == SDL_SCANCODE_UP);  // the reset gave P2 Up its key back
    std::ofstream(file, std::ios::trunc) << SDL_SCANCODE_K << " -1";
    saved.load(file);
    CHECK(saved.key(0, KB::Up) == SDL_SCANCODE_W);

    // Gamepads: a button in use by another action of the player is taken from there; the directions are the d-pad.
    KB pads;
    std::string moved;
    CHECK(pads.pad(0, KB::Kick) == SDL_CONTROLLER_BUTTON_A && pads.pad(0, KB::Punch) == SDL_CONTROLLER_BUTTON_X);
    CHECK(pads.assign_pad(0, KB::Punch, SDL_CONTROLLER_BUTTON_A, &moved) == nullptr);
    CHECK(pads.pad(0, KB::Punch) == SDL_CONTROLLER_BUTTON_A && pads.pad(0, KB::Kick) == kPadNone && moved == "KICK");
    CHECK(pads.pad(1, KB::Kick) == SDL_CONTROLLER_BUTTON_A);  // player 2's pad is their own
    CHECK(pads.assign_pad(0, KB::Up, SDL_CONTROLLER_BUTTON_Y) != nullptr);              // fixed: d-pad and stick
    CHECK(pads.assign_pad(0, KB::Block, SDL_CONTROLLER_BUTTON_DPAD_UP) != nullptr);     // the d-pad is directions
    CHECK(pads.assign_pad(0, KB::Block, kPadRightTrigger) == nullptr && pads.pad(0, KB::Block) == kPadRightTrigger);
    CHECK(pads.save(file));
    KB loaded;
    loaded.load(file);
    CHECK(loaded.pad(0, KB::Punch) == SDL_CONTROLLER_BUTTON_A && loaded.pad(0, KB::Kick) == kPadNone &&
          loaded.pad(0, KB::Block) == kPadRightTrigger);
    // A file of the keys only (before gamepads): its keys, the pads' defaults.
    std::ofstream(file, std::ios::trunc) << "26 22 4 7 5 40 25 10 17 13 11\n82 81 80 79 93 88 92 95 94 97 96\n";
    KB old;
    old.load(file);
    CHECK(old.key(0, KB::Up) == SDL_SCANCODE_W && old.pad(0, KB::Kick) == SDL_CONTROLLER_BUTTON_A);
    CHECK(KB::pad_name(SDL_CONTROLLER_BUTTON_A, PadPlayStation) == "CROSS" && KB::pad_name(kPadNone) == "NONE");
    return 0;
}
