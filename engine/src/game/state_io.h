// The FWM3 snapshot: the board's registers, the typed state and the RAM image as one file. The
// reference's Machine::save_state / load_state keep the original; the game front-end writes and reads
// the same format through these, so snapshots taken by either run load in the other.
#pragma once
#include <functional>
#include <string>

namespace wwf::machine {
struct Machine;
}

namespace wwf::game {

// `extra`: the caller's own state, after the machine's (the reference's Core puts the sound hash,
// the shown row and the sound bytes there; the game front-end keeps the same layout).
bool save_state(machine::Machine &m, const std::string &path, const std::string &extra = {});
using ValidateSnapshotTail = std::function<bool(const std::string &)>;
bool load_state(machine::Machine &m, const std::string &path, std::string *extra = nullptr,
                const ValidateSnapshotTail &validate = {});

}  // namespace wwf::game
