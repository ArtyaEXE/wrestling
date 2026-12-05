#pragma once
#include "game/game.h"
#include "game/process_pool.h"
#include <optional>

namespace wwf::game {
void bind_process_lists(const Symbols &s);
void initialize_process_lists(gsp_t *c);
uint32_t read_process_id(gsp_t *c, uint32_t slot);
void set_process_id(gsp_t *c, uint32_t slot, uint32_t id);
uint32_t process_ticks(gsp_t *c, uint32_t slot);
void set_process_ticks(gsp_t *c, uint32_t slot, uint32_t ticks, unsigned width = 16);
uint32_t process_wake_address(gsp_t *c, uint32_t slot, unsigned width = 32);
void set_process_wake_address(gsp_t *c, uint32_t slot, uint32_t address);
uint32_t next_process_slot(gsp_t *c, uint32_t previous);
uint32_t find_other_process(gsp_t *c, uint32_t id, uint32_t mask);
bool insert_process_before(gsp_t *c);
bool create_special_process(gsp_t *c);
bool create_process(gsp_t *c);
struct AnimationChild {
    uint32_t parent, track, owner, arguments, id, wake;
};
bool create_animation_child(gsp_t *c, const AnimationChild &child, unsigned callback_slots);
bool can_create_process(gsp_t *c, uint32_t start);
bool create(gsp_t *c, uint32_t id, uint32_t start);
bool create(gsp_t *c, uint32_t id, uint32_t start, uint32_t argument);
struct ProcessLocals { uint32_t a8, a9, a10, a11; };
ProcessLocals current_process_locals(const gsp_t *c);
ProcessLocals load_process_locals(gsp_t *c, uint32_t slot);
void publish_process_locals(gsp_t *c, const ProcessLocals &locals);
struct ProcessWake {
    ProcessLocals locals;
    bool scheduled;
};
ProcessWake resume_process_locals(gsp_t *c);
struct ProcessTask {
    uint32_t slot;
    ProcessLocals locals;
};
ProcessTask read_process_task(gsp_t *c);
int sleep_task(gsp_t *c, uint32_t sleeper, uint32_t ticks, uint32_t wake, const ProcessLocals &locals);
int finish_task_walk_carryover(gsp_t *c, int result, const WalkCarryover &walk);
void restore_legacy_walk_operands(gsp_t *c, const WalkCarryover &walk);
ProcessSlot *presentation_task(gsp_t *c, uint32_t owner);
bool reserve_presentation(gsp_t *c, uint32_t owner, PresentationContinuation pending, unsigned words);
bool reserve_match_flow(gsp_t *c, uint32_t owner, MatchFlowExit exit);
void bind_nested_screen_returns(const Symbols &s);
bool begin_nested_screen(gsp_t *c, NestedScreenExit exit);
std::optional<NestedScreenExit> end_nested_screen(gsp_t *c, std::initializer_list<NestedScreenExit> allowed);
bool begin_button_wait(gsp_t *c, ButtonWaitExit exit);
std::optional<ButtonWaitExit> end_button_wait(gsp_t *c);
struct AttractReturn {
    std::optional<AttractExit> exit;
    uint32_t legacy = 0;
};
void bind_attract_return(AttractExit exit, uint32_t address);
bool begin_attract_return(gsp_t *c, AttractExit exit);
AttractReturn take_attract_return(gsp_t *c);
int finish_attract_return(gsp_t *c, uint32_t following, std::initializer_list<AttractExit> allowed);
void revise_presentation(gsp_t *c, uint32_t owner, ProcessSlot &slot, PresentationContinuation pending);
std::optional<PresentationWords> read_presentation_words(gsp_t *c, uint32_t owner, unsigned words);
void restore_presentation(ProcessSlot &slot, PresentationContinuation pending);
void finish_presentation(gsp_t *c, ProcessSlot &slot, unsigned words);
int invalid_presentation(gsp_t *c);
template<class State, class Decode>
State *resume_presentation(gsp_t *c, uint32_t owner, ProcessSlot &slot, unsigned count, Decode decode)
{
    if (auto *state = slot.presentation_if<State>()) return state;
    if (slot.presentation) return nullptr;
    const auto words = read_presentation_words(c, owner, count);
    if (!words) return nullptr;
    const auto state = decode(*words);
    if (!state) return nullptr;
    restore_presentation(slot, *state);
    return slot.presentation_if<State>();
}

void save_process_word(gsp_t *c, uint32_t value);
uint32_t restore_process_word(gsp_t *c);
int resume_original_process(gsp_t *c, uint32_t parent, uint32_t following);
// Invoke the remaining effect routines with their actor and diagnostic call depth.
struct ActorFrame {
    ActorFrame(gsp_t *c, uint32_t actor, unsigned slots);
    ~ActorFrame();
    ActorFrame(const ActorFrame &) = delete;
    ActorFrame &operator=(const ActorFrame &) = delete;
private:
    gsp_t *cpu;
    uint32_t owner;
    unsigned slots;
};
bool can_spawn_processes(gsp_t *c, uint32_t wake, unsigned count);
std::optional<uint32_t> spawn_process(gsp_t *c, uint32_t parent, uint32_t id, uint32_t wake,
                                      const ProcessLocals &locals);
void project_process_creation(gsp_t *c, uint32_t slot, uint32_t id, uint32_t wake);
std::optional<uint32_t> create_child_with_diagnostics(gsp_t *c, uint32_t parent, uint32_t id, uint32_t wake,
                                                      const ProcessLocals &locals, unsigned saved_slots,
                                                      std::optional<uint32_t> exhausted_caller = std::nullopt);
bool try_restart_process(gsp_t *c, uint32_t slot, uint32_t id, uint32_t wake, const ProcessLocals &locals);
enum class ProtectedProcesses { keep, include };
void remove_processes_by_id(gsp_t *c, uint32_t parent, uint32_t id,
                            ProtectedProcesses protected_processes = ProtectedProcesses::keep);
bool remove_process_slot(gsp_t *c, uint32_t parent, uint32_t target, uint32_t caller);
void continue_after_task_yield(gsp_t *c);
bool owns_process_frame(gsp_t *c);
void resume_frame_queue(gsp_t *c);
void start_frame_queue(gsp_t *c);
int begin_process_tick(gsp_t *c);
bool update_play_timer(gsp_t *c);
bool remove_process(gsp_t *c);
bool remove_process_class(gsp_t *c);
bool remove_including_protected(gsp_t *c);
bool remove_masked_processes(gsp_t *c);
bool transfer_process(gsp_t *c);
// True when dispatch returns to its caller, false when the next process takes control.
bool dispatch_next(gsp_t *c);
bool register_process_lifecycle(const SymbolLookup &sym, std::string &error);
}
