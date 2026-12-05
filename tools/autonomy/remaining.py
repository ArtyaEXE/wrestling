"""Count the remaining acceptance items in a complete autonomy audit."""
import argparse
from collections import defaultdict
import gzip
import json
from pathlib import Path


MACHINE_SITES = {
    'register-file', 'register-index', 'stack-register', 'stack-convention',
    'cpu-state', 'other-gsp-member', 'compatibility-call-or-jump', 'dispatch-or-fallback',
}
TRANSFERS = {'compatibility-call-or-jump', 'dispatch-or-fallback'}

# Local buffers and input tables reviewed at sites outside the machine-dependent sources.
HOST_ARRAYS = {
    'engine/src/audio/player.cpp': {'t'},
    'engine/src/cmos_settings.cpp': {'lines'},  # The three local strings in cmos_set_message.
    # Symbol names for the two C++ continuations and the typed attract callback table.
    # Their registrations and call targets are tracked by the callback analysis.
    'engine/src/game/attract_bios.cpp': {'kBioButtonReturn', 'kHintButtonReturn'},
    'engine/src/game/attract_screens.cpp': {'button_returns', 'attract_finishes', 'secret_steps'},
    'engine/src/game/camera.cpp': {'live'},
    # initialize_ring_lines writes the eight sets of geometry endpoints as words.
    'engine/src/game/confine.cpp': {'lines'},
    # Constant integer damage rows. The parity benches erase the corresponding ROM data.
    'engine/src/game/damage_rules.h': {'kStrikeDamage', 'kMatchDamageScale'},
    # Script references bound by name for each wrestler, compared against the erased ROM tables.
    'engine/src/game/reactions.cpp': {'impact_animations'},
    'engine/src/game/reaction_animations.cpp': {'kSingleAnimations', 'kFacingAnimations'},
    # Typed input sequences and their C++ callbacks. Their wake addresses are
    # tracked separately by the callback and process-continuation analysis.
    'engine/src/game/charge_moves.cpp': {'entries'},
    'engine/src/game/fast_walk.cpp': {'phase_names', 'wakes', 'handlers'},
    'engine/src/game/fighter_motion.h': {'fighter_animation_exit_symbols'},  # FWM3 bindings for four typed continuations.
    'engine/src/game/grab_toss.cpp': {'moves', 'handlers'},
    'engine/src/game/headhold_moves.cpp': {'moves', 'handlers'},
    'engine/src/game/hold_combos.cpp': {'combos', 'handlers'},
    'engine/src/game/roll_uppercut.cpp': {'steps'},
    'engine/src/input.cpp': {'kKeys', 'kButtons'},
    'engine/src/renderer.cpp': {'key', 'value'},
    'engine/src/script.cpp': {'sticks', 'buttons'},
}
# Operator adjustment/diagnostic tables are outside the game acceptance scope.
# The corresponding original call sites are marked cabinet_only in indirect-sites.tsv.
CABINET_TABLE_MODULES = {'adjust', 'menu'}


def count(report):
    if report['schema'] != 1 or not report['units'] or report['link']['missing_compile_commands'] or any(
        not unit['ast_ok'] for unit in report['units']
    ):
        raise ValueError('remaining work requires a complete project AST and link inventory')

    source_items = defaultdict(set)
    machine_sites, transfers = set(), set()
    unknown_sources = set()
    has_translated = report['link_checks']['game_modules'] or report['link_checks']['game_archive']
    for site in report['sites']:
        if site['status'] == 'excluded':
            continue
        location, family = site['location'], site['family']
        path = location.rsplit(':', 2)[0]
        if family in MACHINE_SITES:
            source_items[path].add(location)
            machine_sites.add(location)
            if family in TRANSFERS:
                transfers.add(location)
        elif site['status'] == 'unknown':
            if family == 'unclassified-array' and (
                site['operand'] in HOST_ARRAYS.get(path, ()) or
                (not has_translated and path == 'engine/src/machine/no_translated_modules.cpp'
                 and site['operand'] == 'gsp_modules')
            ):
                continue
            source_items[path].add(location)
            unknown_sources.add(location)

    # A family is the existing generator/decoder audit's structural equivalence class.
    programs = [move for move in report['moves'] if move['processor_steps']]
    assignments = [address for rule in report['move_rules'].values() for address in rule['addresses']]
    if sorted(assignments) != sorted(move['address'] for move in programs) or any(
        step[1] == 'unknown' for move in report['moves'] for step in move['steps']
    ):
        raise ValueError('decoder classification or family coverage is incomplete')
    step_count = sum(len(move['steps']) for move in report['moves'])
    linked = report['linked_moves']
    if (linked['program_rows'] != len(report['moves']) or linked['instruction_rows'] != step_count or
        report['link_checks']['move_steps_linked'] != bool(step_count)):
        raise ValueError('linked decoder and generated inventory differ')

    tables = defaultdict(set)
    excluded_slots = 0
    original_routes = defaultdict(set)
    for site in report['original_indirect']:
        original_routes[site['source'].split('.', 1)[0].lower()].add(site['origin'])
    cabinet_only = {module for module in CABINET_TABLE_MODULES if original_routes[module] == {'cabinet_only'}}
    for slot in report['unresolved_table_slots']:
        if slot['module'] in cabinet_only:
            excluded_slots += 1
            continue
        tables[(slot['module'], slot['owner_label'])].add(slot['site'])

    # Repeat the agreed acceptance of settings, picture, sound and game routes on the final EXE.
    counts = dict(cpp_files=len(source_items), move_families=len(report['move_rules']),
                  original_tables=len(tables), final_acceptance=1)
    return dict(revision=report['revision'], items=counts, total=sum(counts.values()),
                source_locations=len(machine_sites), transfer_locations=len(transfers),
                source_review_locations=len(unknown_sources), processor_programs=len(programs),
                processor_steps=sum(move['processor_steps'] for move in programs),
                open_original_slots=sum(map(len, tables.values())), excluded_cabinet_slots=excluded_slots,
                unknown_indirect_calls=report['cpp_indirect_summary']['unknown_call_sites'],
                source_files={path: sorted(locations) for path, locations in sorted(source_items.items())},
                families={key: rule['addresses'] for key, rule in sorted(report['move_rules'].items())},
                tables={f'{module}:{label}': sorted(slots) for (module, label), slots in sorted(tables.items())})


def summary(result):
    return {key: value for key, value in result.items() if key not in ('source_files', 'families', 'tables')}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inventory', type=Path, help='inventory.json.gz produced by tools/autonomy/audit.py')
    parser.add_argument('--json', action='store_true', help='include the exact members of each item')
    args = parser.parse_args()
    with gzip.open(args.inventory, 'rt', encoding='utf8') as stream:
        result = count(json.load(stream))
    print(json.dumps(result if args.json else summary(result), indent=2))


if __name__ == '__main__':
    main()
