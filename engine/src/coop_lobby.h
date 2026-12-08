#pragma once
#include <cstdint>
#include <functional>
#include <string>
namespace wwf {
class CoopLink;
class FrontMenu;
class Renderer;
std::string coop_relay_endpoint(const char *executable);
enum class LobbyResult { play, back, quit };
LobbyResult enter_lobby(CoopLink &link, FrontMenu &menu, Renderer &renderer, const std::function<void()> &pump_audio);
uint64_t coop_signature(const char *executable, uint64_t initial_hash);
}
