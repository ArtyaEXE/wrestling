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
inline int lobby_action_y(int row, int count) { return count > 3 ? 157 + 25 * row : 164 + 32 * row; }
LobbyResult enter_lobby(CoopLink &link, FrontMenu &menu, Renderer &renderer, const std::function<void()> &pump_audio);
uint64_t coop_signature(const char *executable, uint64_t initial_hash);
}
