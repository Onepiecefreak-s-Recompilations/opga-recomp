get_filename_component(MKW_TEST_RUNTIME_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# Keep these independent from Aurora's BUILD_TESTING option: they validate the
# project's host-platform contracts, not Aurora's third-party test suite.
enable_testing()
if(MKW_BUILD_PSQ_TESTS)
    add_executable(opga_psq_helpers_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/psq_helpers_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/ppc_quantized.cpp")
    target_include_directories(opga_psq_helpers_tests PRIVATE
        "${MKW_TEST_RUNTIME_DIR}/tests/psq_memory"
        "${MKW_TEST_RUNTIME_DIR}/include/isa"
        "${MKW_TEST_RUNTIME_DIR}/include")
    target_compile_features(opga_psq_helpers_tests PRIVATE cxx_std_17)
    target_compile_options(opga_psq_helpers_tests PRIVATE
        -O2 -fno-fast-math -ffp-contract=off -fno-slp-vectorize)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
        target_compile_options(opga_psq_helpers_tests PRIVATE
            -march=x86-64-${MKW_X86_CPU_PROFILE})
    endif()
    set_target_properties(opga_psq_helpers_tests PROPERTIES UNITY_BUILD OFF)
    add_test(NAME opga_psq_helpers_tests COMMAND opga_psq_helpers_tests)
    add_test(NAME opga_psq_reserved_tests COMMAND "${CMAKE_COMMAND}"
        "-DPSQ_TEST_EXECUTABLE=$<TARGET_FILE:opga_psq_helpers_tests>"
        -P "${MKW_TEST_RUNTIME_DIR}/tests/psq_reserved_tests.cmake")

    add_executable(opga_psq_gqr_state_free_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/psq_gqr_state_free_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/ppc_quantized.cpp")
    target_include_directories(opga_psq_gqr_state_free_tests PRIVATE
        "${MKW_TEST_RUNTIME_DIR}/tests/psq_memory"
        "${MKW_TEST_RUNTIME_DIR}/include/isa"
        "${MKW_TEST_RUNTIME_DIR}/include")
    target_compile_features(opga_psq_gqr_state_free_tests PRIVATE cxx_std_17)
    target_compile_options(opga_psq_gqr_state_free_tests PRIVATE
        -O2 -fno-fast-math -ffp-contract=off -fno-slp-vectorize)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
        target_compile_options(opga_psq_gqr_state_free_tests PRIVATE
            -march=x86-64-${MKW_X86_CPU_PROFILE})
    endif()
    set_target_properties(opga_psq_gqr_state_free_tests PROPERTIES UNITY_BUILD OFF)
    add_test(NAME opga_psq_gqr_state_free_tests COMMAND opga_psq_gqr_state_free_tests)
endif()

add_executable(opga_ppc_cr_logical_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/ppc_cr_logical_tests.cpp")
target_include_directories(opga_ppc_cr_logical_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_compile_features(opga_ppc_cr_logical_tests PRIVATE cxx_std_17)
target_compile_options(opga_ppc_cr_logical_tests PRIVATE
    -fno-fast-math -ffp-contract=off)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
    target_compile_options(opga_ppc_cr_logical_tests PRIVATE -march=x86-64-${MKW_X86_CPU_PROFILE})
endif()
set_target_properties(opga_ppc_cr_logical_tests PROPERTIES UNITY_BUILD OFF)
add_test(NAME opga_ppc_cr_logical_tests COMMAND opga_ppc_cr_logical_tests)

add_executable(opga_platform_paths_tests "${MKW_TEST_RUNTIME_DIR}/tests/platform_paths_tests.cpp")
target_link_libraries(opga_platform_paths_tests PRIVATE opga_platform)
target_compile_features(opga_platform_paths_tests PRIVATE cxx_std_17)
add_test(NAME opga_platform_paths_tests COMMAND opga_platform_paths_tests)

add_executable(opga_interpolation_load_control_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/interpolation_load_control_tests.cpp")
target_include_directories(opga_interpolation_load_control_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/../third_party/aurora/lib")
target_compile_features(opga_interpolation_load_control_tests PRIVATE cxx_std_20)
add_test(NAME opga_interpolation_load_control_tests COMMAND opga_interpolation_load_control_tests)

add_executable(opga_runtime_config_tests "${MKW_TEST_RUNTIME_DIR}/tests/runtime_config_tests.cpp")
target_include_directories(opga_runtime_config_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_runtime_config_tests PRIVATE cxx_std_20)
add_test(NAME opga_runtime_config_tests COMMAND opga_runtime_config_tests)

# The mod system's site layer (runtime/src/mods/sites.cpp) against a fake function registry.
add_executable(opga_sites_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/sites_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp")
target_include_directories(opga_sites_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_sites_tests PRIVATE cxx_std_20)
add_test(NAME opga_sites_tests COMMAND opga_sites_tests)

# The Hook Hub (runtime/src/mods/hook_hub.cpp) on the site layer and the same kind of fake registry.
add_executable(opga_hook_hub_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/hook_hub_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp")
target_include_directories(opga_hook_hub_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src"
    "${MKW_TEST_RUNTIME_DIR}/tests")
target_compile_features(opga_hook_hub_tests PRIVATE cxx_std_20)
add_test(NAME opga_hook_hub_tests COMMAND opga_hook_hub_tests)

# The bundled-mod frame (runtime/src/mods/bundled/registry.cpp): two test mods turned on and off.
add_executable(opga_bundled_mods_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/bundled_mods_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/bundled/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp")
target_include_directories(opga_bundled_mods_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src"
    "${MKW_TEST_RUNTIME_DIR}/tests")
target_compile_features(opga_bundled_mods_tests PRIVATE cxx_std_20)
add_test(NAME opga_bundled_mods_tests COMMAND opga_bundled_mods_tests)

# The mod loader core (runtime/src/mods/{version,manifest,loader}.cpp, docs/mod-system-phase1.md step 1): semver,
# mod.toml, discovery, the load plan and the set hash, on mods folders the test writes under the temp directory; and
# the boot plan, the load report and the set cache of step 2 (runtime/src/mods/report.cpp).
add_executable(opga_mod_loader_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/mod_loader_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/loader.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/report.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/file_layers.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/manifest.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/version.cpp")
target_include_directories(opga_mod_loader_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_mod_loader_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_mod_loader_tests PRIVATE cxx_std_20)
add_test(NAME opga_mod_loader_tests COMMAND opga_mod_loader_tests)

# The FSM node table writer, the range map and the composed oga2.apf (runtime/src/mods/{fsm_writer,composed_file,
# archive_compose}.cpp, docs/mod-system-phase2.md step 1). The disc checks read the workspace's extracted disc
# (data/extract/files/oga2.apf, or OPGA_TEST_DISC_APF) and are skipped without it.
get_filename_component(MKW_TEST_DISC_APF "${MKW_TEST_RUNTIME_DIR}/../../../data/extract/files/oga2.apf" ABSOLUTE)
set(MKW_MOD_ARCHIVE_SOURCES
    "${MKW_TEST_RUNTIME_DIR}/src/mods/fsm_writer.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/composed_file.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/cache_file.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/pack_edit.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/gx_texture.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/bank_compose.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/archive_compose.cpp")
add_executable(opga_fsm_writer_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/fsm_writer_tests.cpp"
    ${MKW_MOD_ARCHIVE_SOURCES})
target_include_directories(opga_fsm_writer_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_fsm_writer_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_fsm_writer_tests PRIVATE "OPGA_TEST_DISC_APF=\"${MKW_TEST_DISC_APF}\"")
target_compile_features(opga_fsm_writer_tests PRIVATE cxx_std_20)
add_test(NAME opga_fsm_writer_tests COMMAND opga_fsm_writer_tests)
set_tests_properties(opga_fsm_writer_tests PROPERTIES TIMEOUT 120)

# The AFS writer, the ports of ADXF's partition load and lookup, and the composed AFS files
# (runtime/src/mods/afs_writer.cpp, docs/mod-system-phase2.md step 2). The disc checks read the workspace's extracted
# oga_bgm.afs and eventeng.afs (data/extract/files, or OPGA_TEST_DISC_FILES) and are skipped without them.
get_filename_component(MKW_TEST_DISC_FILES "${MKW_TEST_RUNTIME_DIR}/../../../data/extract/files" ABSOLUTE)
add_executable(opga_afs_writer_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/afs_writer_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/afs_writer.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/cache_file.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/composed_file.cpp")
target_include_directories(opga_afs_writer_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_compile_definitions(opga_afs_writer_tests PRIVATE "OPGA_TEST_DISC_FILES=\"${MKW_TEST_DISC_FILES}\"")
target_compile_features(opga_afs_writer_tests PRIVATE cxx_std_20)
add_test(NAME opga_afs_writer_tests COMMAND opga_afs_writer_tests)
set_tests_properties(opga_afs_writer_tests PROPERTIES TIMEOUT 120)

# Pack entry edits (runtime/src/mods/pack_edit.cpp, docs/mod-system-phase2.md step 3): pack.toml, the rebuilt pack, E3
# merging, the method 3 / 7 decoders and the pack as a replaced oga2.apf entry. The disc checks read packs of the
# workspace's extracted oga2.apf (as opga_fsm_writer_tests) and are skipped without it.
add_executable(opga_pack_edit_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/pack_edit_tests.cpp"
    ${MKW_MOD_ARCHIVE_SOURCES})
target_include_directories(opga_pack_edit_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_pack_edit_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_pack_edit_tests PRIVATE "OPGA_TEST_DISC_APF=\"${MKW_TEST_DISC_APF}\"")
target_compile_features(opga_pack_edit_tests PRIVATE cxx_std_20)
add_test(NAME opga_pack_edit_tests COMMAND opga_pack_edit_tests)
set_tests_properties(opga_pack_edit_tests PROPERTIES TIMEOUT 300)

# GX textures, TPL files, PNG pictures and pack.toml op = "pictures" (runtime/src/mods/gx_texture.cpp, P244): every
# format's colours, palettes, CMPR, the TPL layout, PNG colour types, the pictures rows; the disc checks read the TPLs of
# eleven packs of the workspace's extracted oga2.apf (as opga_fsm_writer_tests) and are skipped without it.
add_executable(opga_gx_texture_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/gx_texture_tests.cpp"
    ${MKW_MOD_ARCHIVE_SOURCES})
target_include_directories(opga_gx_texture_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_gx_texture_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_gx_texture_tests PRIVATE "OPGA_TEST_DISC_APF=\"${MKW_TEST_DISC_APF}\"")
target_compile_features(opga_gx_texture_tests PRIVATE cxx_std_20)
add_test(NAME opga_gx_texture_tests COMMAND opga_gx_texture_tests)
set_tests_properties(opga_gx_texture_tests PROPERTIES TIMEOUT 120)

# .nxd bank slots (runtime/src/mods/bank_compose.cpp, docs/mod-system-phase2.md step 4): slot names, offsets, padding,
# appends, conflicts and refusals on synthetic banks inside a synthetic oga2.apf, and the five banks of the workspace's
# extracted oga2.apf (as opga_fsm_writer_tests; skipped without it).
add_executable(opga_bank_compose_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/bank_compose_tests.cpp"
    ${MKW_MOD_ARCHIVE_SOURCES})
target_include_directories(opga_bank_compose_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_bank_compose_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_bank_compose_tests PRIVATE "OPGA_TEST_DISC_APF=\"${MKW_TEST_DISC_APF}\"")
target_compile_features(opga_bank_compose_tests PRIVATE cxx_std_20)
add_test(NAME opga_bank_compose_tests COMMAND opga_bank_compose_tests)
set_tests_properties(opga_bank_compose_tests PROPERTIES TIMEOUT 300)

# Table schemas and patches (runtime/src/mods/tables.cpp, docs/mod-system-phase2.md step 5): the schema and patch
# parsers, the embedded schemas, the merge per cell, key lookup, type and range errors, the apply step on a buffer that
# stands for guest RAM; and the embedded schemas against the workspace's main.dol (data/extract/sys/main.dol, or
# OPGA_TEST_DISC_DOL; skipped without it).
get_filename_component(MKW_TEST_DISC_DOL "${MKW_TEST_RUNTIME_DIR}/../../../data/extract/sys/main.dol" ABSOLUTE)
add_executable(opga_tables_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/tables_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables.cpp"
    "${MKW_MOD_SCHEMAS_SOURCE}")
target_include_directories(opga_tables_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_tables_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_tables_tests PRIVATE "OPGA_TEST_DISC_DOL=\"${MKW_TEST_DISC_DOL}\""
    "OPGA_TEST_DISC_FILES=\"${MKW_TEST_DISC_FILES}\"")
target_compile_features(opga_tables_tests PRIVATE cxx_std_20)
add_test(NAME opga_tables_tests COMMAND opga_tables_tests)

# Hidden content (runtime/src/mods/content_remove.cpp, docs/mod-system-phase2.md step 6): content/remove.toml, its ids
# and the union, the refusal of a list without entries, the arrangement of a list's slots (mods/menu_entries.h) and
# the report's "Hidden content" section.
add_executable(opga_content_remove_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/content_remove_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/content_remove.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/loader.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/report.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/file_layers.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/manifest.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/version.cpp")
target_include_directories(opga_content_remove_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_content_remove_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_content_remove_tests PRIVATE cxx_std_20)
add_test(NAME opga_content_remove_tests COMMAND opga_content_remove_tests)

# User mod options (runtime/src/mods/options.cpp, docs/mod-system-phase3.md step 6): options.toml of every type and its
# refusals, the checks of a value, the stored-value fallback, the live store across a write to a temporary Config.toml
# (RuntimeConfigFile::WriteSettingFile) and the report's "Options" section.
add_executable(opga_mod_options_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/mod_options_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/options.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/loader.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/report.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/file_layers.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/manifest.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/version.cpp")
target_include_directories(opga_mod_options_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_mod_options_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_mod_options_tests PRIVATE cxx_std_20)
target_link_libraries(opga_mod_options_tests PRIVATE Threads::Threads)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_mod_options_tests PRIVATE advapi32)
endif()
add_test(NAME opga_mod_options_tests COMMAND opga_mod_options_tests)

# The Luau script host (runtime/src/mods/script_host.cpp, docs/mod-system-phase3.md step 4) on the fixtures of
# runtime/tests/mods/scripts-* and temporary mods: the sandbox, require, the load / per-call / per-frame budget, the
# pass-through after an error, two VMs isolated, the capability and load-phase checks, the report rows.
add_executable(opga_script_host_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/script_host_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_host.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/manifest.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/version.cpp")
target_include_directories(opga_script_host_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_include_directories(opga_script_host_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_script_host_tests PRIVATE cxx_std_20)
target_compile_definitions(opga_script_host_tests PRIVATE
    "OPGA_TEST_MOD_FIXTURES=\"${MKW_TEST_RUNTIME_DIR}/tests/mods\"")
target_link_libraries(opga_script_host_tests PRIVATE opga::luau)
add_test(NAME opga_script_host_tests COMMAND opga_script_host_tests)
set_tests_properties(opga_script_host_tests PROPERTIES TIMEOUT 60)

if(MKW_PLATFORM_MACOS)
    set(MKW_MEMORY_TEST_MAPPING_SOURCE "${MKW_TEST_RUNTIME_DIR}/src/guest_flat_memory_macos.cpp")
else()
    set(MKW_MEMORY_TEST_MAPPING_SOURCE "${MKW_TEST_RUNTIME_DIR}/src/guest_flat_memory.cpp")
endif()
add_executable(opga_memory_access_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/memory_access_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_memory_access_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_compile_features(opga_memory_access_tests PRIVATE cxx_std_20)
target_compile_options(opga_memory_access_tests PRIVATE -fno-fast-math -ffp-contract=off)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_memory_access_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_memory_access_tests COMMAND opga_memory_access_tests)
set_tests_properties(opga_memory_access_tests PROPERTIES TIMEOUT 60)

# Mod RAM and the runtime arena (runtime/src/mods/mod_ram.cpp, docs/mod-system-phase3.md step 1): the arena's first
# fit, free, merge, alignment, owner rows and exhaustion; on the shipped memory map the three windows aliasing at both
# ends, one host range across 0x81800000, 0x82000000 unmapped, the widened GX / AX helpers and the thunk pool's traps.
add_executable(opga_mod_ram_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/mod_ram_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_mod_ram_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_mod_ram_tests PRIVATE cxx_std_20)
target_compile_options(opga_mod_ram_tests PRIVATE -fno-fast-math -ffp-contract=off)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_mod_ram_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_mod_ram_tests COMMAND opga_mod_ram_tests)
set_tests_properties(opga_mod_ram_tests PROPERTIES TIMEOUT 60)

# The tables relocation (runtime/src/mods/tables_relocation.cpp, docs/mod-system-phase4.md step 2): the fill of a copy per
# fill kind with the gap rules (past-end rows, row 0 above the first extended id, a searched table's terminator), a
# data_refs rewrite on a fake DOL word, the relocated view a schema patch writes through (the copy changes, the vanilla
# table does not), Resolve / Address / TexManSlot with and without a layout, the guard's hits, and the arena reservation
# of the tables region before the bundled blocks.
add_executable(opga_tables_relocation_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/tables_relocation_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}"
    "${MKW_MOD_SCHEMAS_SOURCE}")
target_include_directories(opga_tables_relocation_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_tables_relocation_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_tables_relocation_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_tables_relocation_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_tables_relocation_tests COMMAND opga_tables_relocation_tests)
set_tests_properties(opga_tables_relocation_tests PROPERTIES TIMEOUT 60)

# The registries (runtime/src/mods/registry.cpp, docs/mod-system-phase4.md step 3): the embedded vanilla entries against
# main.dol (OPGA_TEST_DISC_DOL; skipped without it) as the schemas' registry namespaces, content files, adds and edits with their
# refusals, flags (from a base, edits, the mask-flag refusal), extended-id allocation through the id map (load order,
# the 0x40-0x5F gap, the 65th character, reserved ids, a re-added mod), the map's round trip and a refused map, the
# rows FillCopies gives extended entries, Limit and MaskBits; table patches on registry ids (phase 4 step 7: keys and
# values by string id, the relocated schemas' extended rows, numbers and unknown names). Phase 9 step 2
# (docs/mod-system-phase9.md): the status, item_effect, item and hazard registries against main.dol (the type records,
# ApplyStatusEffect's jump table, the item-effect setters and mirror masks), their content files and refusals
# (status_content.cpp, item_content.cpp), the hit types, the shared item / hazard id block and the words left vanilla;
# phase 9 step 6: the count spaces of PlanWords and the appended types (item_types.cpp: keys, records, rows, attacks);
# phase 9 step 8: the object_type remap table (object_remap.cpp: the bases, a chain, a loop, the identity); phase 9 step 12:
# the item behaviour plan (item_behaviour.cpp: touch and ai data, the heal amount); phase 9 step 15: appear rows,
# appear.toml and the appear-table edit (item_appear.cpp).
add_executable(opga_registry_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/registry_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/status_content.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/item_content.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/item_types.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/object_remap.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/item_behaviour.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/item_appear.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}"
    "${MKW_MOD_SCHEMAS_SOURCE}"
    "${MKW_MOD_REGISTRIES_SOURCE}")
target_include_directories(opga_registry_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_registry_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_registry_tests PRIVATE "OPGA_TEST_DISC_DOL=\"${MKW_TEST_DISC_DOL}\"")
target_compile_features(opga_registry_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_registry_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_registry_tests COMMAND opga_registry_tests)
set_tests_properties(opga_registry_tests PROPERTIES TIMEOUT 60)

# The status side block (runtime/include/mods/status_side.h; docs/mod-system-phase9.md L2 and step 4) on a buffer for
# guest RAM: the rules of a plan, the one order across both arrays (the base's floor, renumbering past 0xF0), blocks,
# hidden entries, groups, ends_on, the reset and the tick arithmetic.
add_executable(opga_status_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/status_side_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/status_side.cpp")
target_include_directories(opga_status_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_status_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_status_tests PRIVATE cxx_std_20)
add_test(NAME opga_status_tests COMMAND opga_status_tests)
set_tests_properties(opga_status_tests PROPERTIES TIMEOUT 60)

# The runtime HUD layer's pure part (runtime/include/mods/status_hud.h; docs/mod-system-phase9.md L6 and step 14): the
# look.icon keys (adds, edits, the default name, refusals), the icon plan by string id and the layout of the icons.
add_executable(opga_status_hud_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/status_hud_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/status_hud.cpp")
target_include_directories(opga_status_hud_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_status_hud_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_status_hud_tests PRIVATE cxx_std_20)
add_test(NAME opga_status_hud_tests COMMAND opga_status_hud_tests)
set_tests_properties(opga_status_hud_tests PROPERTIES TIMEOUT 60)

# Status behaviour (runtime/include/mods/status_behaviour.h; docs/mod-system-phase9.md step 10) on a buffer for guest RAM:
# the rules of a plan, the speed product, contact passing, the water end, the cleanse list, the rotation angles, the
# button shuffle and the added mirror bits (contact, water and the cleanse have no direct entry).
add_executable(opga_status_behaviour_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/status_behaviour_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/status_behaviour.cpp")
target_include_directories(opga_status_behaviour_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_status_behaviour_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_status_behaviour_tests PRIVATE cxx_std_20)
add_test(NAME opga_status_behaviour_tests COMMAND opga_status_behaviour_tests)
set_tests_properties(opga_status_behaviour_tests PROPERTIES TIMEOUT 60)

# Reskinned stages (runtime/src/mods/stage_content.cpp, docs/mod-system-phase5.md step 2): the vanilla stage file names
# against main.dol (OPGA_TEST_DISC_DOL; skipped without it), the canonical names, every stage.toml key and its refusals,
# the stage refusals of the registry (no base, db0-db7), the rows written into relocated copies on a buffer, the music
# patch row, the archive files, a file written back to its base's name, and the routes of the base-keyed switches.
add_executable(opga_stage_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/stage_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_content.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    ${MKW_MOD_ARCHIVE_SOURCES}
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}"
    "${MKW_MOD_SCHEMAS_SOURCE}"
    "${MKW_MOD_REGISTRIES_SOURCE}")
target_include_directories(opga_stage_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_stage_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_stage_tests PRIVATE "OPGA_TEST_DISC_DOL=\"${MKW_TEST_DISC_DOL}\"")
target_compile_features(opga_stage_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_stage_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_stage_tests COMMAND opga_stage_tests)
set_tests_properties(opga_stage_tests PROPERTIES TIMEOUT 60)

# Fighters with their own code and files (runtime/src/mods/chara_content.cpp, docs/mod-system-phase6.md step 2): the
# secret names against main.dol (skipped without it), the canonical names, every character.toml key and its problems,
# the refusals of a fighter without a base, the template fill, the rows written into relocated copies on a buffer, the
# stats patch rows, the archive files and alias rules, ConfirmFiles, and the stage flag role (P194: files.stage_flag,
# the PNG / TPL texture, its mod RAM block and the record it points).
add_executable(opga_chara_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/chara_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/chara_content.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/chara_stage_flag.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_pages_layout.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    ${MKW_MOD_ARCHIVE_SOURCES}
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}"
    "${MKW_MOD_SCHEMAS_SOURCE}"
    "${MKW_MOD_REGISTRIES_SOURCE}")
target_include_directories(opga_chara_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_chara_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_chara_tests PRIVATE "OPGA_TEST_DISC_DOL=\"${MKW_TEST_DISC_DOL}\"")
target_compile_features(opga_chara_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_chara_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_chara_tests COMMAND opga_chara_tests)
set_tests_properties(opga_chara_tests PROPERTIES TIMEOUT 60)

# Extended supports in battle (runtime/src/mods/support_content.cpp, docs/mod-system-phase9.md step 9): the object types
# and canonical codes, the support.toml keys and refusals, the rows on a buffer, ConfirmFiles, the archive files and the
# support_actor bit table.
add_executable(opga_support_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/support_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/support_content.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    ${MKW_MOD_ARCHIVE_SOURCES}
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}"
    "${MKW_MOD_SCHEMAS_SOURCE}"
    "${MKW_MOD_REGISTRIES_SOURCE}")
target_include_directories(opga_support_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_support_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_support_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_support_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_support_tests COMMAND opga_support_tests)
set_tests_properties(opga_support_tests PROPERTIES TIMEOUT 60)

# The costume registry (runtime/src/mods/costumes.cpp, docs/mod-system-phase6.md step 3): the vanilla counts against
# main.dol (OPGA_TEST_DISC_DOL; skipped without it), the content keys and refusals, the index rule, save_fallback, the
# owned state through the record bits and the mod save store, costume.unlock, the labels, the attribute count byte and
# the points costume.list / costume.owned / costume.label (runtime/src/mods/points/costume.cpp) on the hub.
add_executable(opga_costume_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/costume_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/costumes.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/costume_picker_layout.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/points/costume.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_bindings.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/save_store.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}"
    "${MKW_MOD_SCHEMAS_SOURCE}"
    "${MKW_MOD_REGISTRIES_SOURCE}")
target_include_directories(opga_costume_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src"
                                                      "${MKW_TEST_RUNTIME_DIR}/tests")
target_include_directories(opga_costume_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_costume_tests PRIVATE "OPGA_TEST_DISC_DOL=\"${MKW_TEST_DISC_DOL}\"")
target_compile_features(opga_costume_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_costume_tests PRIVATE dbghelp)
endif()
target_link_libraries(opga_costume_tests PRIVATE Threads::Threads)
add_test(NAME opga_costume_tests COMMAND opga_costume_tests)
set_tests_properties(opga_costume_tests PROPERTIES TIMEOUT 60)

# The stage select's runtime pages (runtime/src/mods/stage_pages_layout.cpp, docs/mod-system-phase5.md step 9): the page
# layout for 0, 1, 20, 21 and 41 visible extended stages, the L / R ring, the picture indexes, the box filter and the
# GX RGBA8 tiles. The guest side (stage_pages.cpp) runs in the game cases stage-pages, stage-pages-pick, stage-pages-locked.
add_executable(opga_stage_pages_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/stage_pages_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_pages_layout.cpp")
target_include_directories(opga_stage_pages_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_stage_pages_tests PRIVATE cxx_std_20)
add_test(NAME opga_stage_pages_tests COMMAND opga_stage_pages_tests)
set_tests_properties(opga_stage_pages_tests PROPERTIES TIMEOUT 60)

# Voice sets (runtime/src/mods/chara_voices.cpp, docs/mod-system-phase6.md step 9): the slot names, [voices] and its
# warnings, the lines against an opponent, cue resolution, the offset compensation (Luffy's variant-2 offset against
# main.dol, OPGA_TEST_DISC_DOL; skipped without it), PickVoiceId's callers and the plan. The guest side
# (mods/points/fighter.cpp) runs in the game cases voice-set and voice-identity.
add_executable(opga_voice_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/voice_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/chara_voices.cpp")
target_include_directories(opga_voice_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_voice_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_voice_tests PRIVATE "OPGA_TEST_DISC_DOL=\"${MKW_TEST_DISC_DOL}\"")
target_compile_features(opga_voice_tests PRIVATE cxx_std_20)
add_test(NAME opga_voice_tests COMMAND opga_voice_tests)
set_tests_properties(opga_voice_tests PROPERTIES TIMEOUT 60)

# The character select's runtime pages (runtime/src/mods/chara_pages_layout.cpp, docs/mod-system-phase6.md step 7): the
# page layout for 0, 1, 24, 25 and 64 fighters, the Z ring, the fighter cells of both grids, the pack groups and the
# picture indexes. The guest side (chara_pages.cpp) runs in the game cases chara-pages, chara-pages-pick, chara-pages-locked.
add_executable(opga_chara_pages_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/chara_pages_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/chara_pages_layout.cpp")
target_include_directories(opga_chara_pages_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_chara_pages_tests PRIVATE cxx_std_20)
add_test(NAME opga_chara_pages_tests COMMAND opga_chara_pages_tests)
set_tests_properties(opga_chara_pages_tests PROPERTIES TIMEOUT 60)

# The All Support list's runtime lists (runtime/src/mods/support_pages_layout.cpp, docs/mod-system-phase9.md step 16):
# the list count, the six typed pages of a list, the Z ring and the first filled page. The guest side
# (support_pages.cpp) runs in the game cases support-select-list, support-select-pick, chart-support-icon, support-names.
add_executable(opga_support_pages_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/support_pages_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/support_pages_layout.cpp")
target_include_directories(opga_support_pages_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_support_pages_tests PRIVATE cxx_std_20)
add_test(NAME opga_support_pages_tests COMMAND opga_support_pages_tests)
set_tests_properties(opga_support_pages_tests PROPERTIES TIMEOUT 60)

# The Command Chart's names (runtime/src/mods/command_chart_names.cpp, docs/mod-system-phase6.md step 8): the lang/ keys
# chart.<name>.0-24, the names collected, the size of a text picture at the chart's 23-px names, the report's index list.
# The guest side (command_chart.cpp) runs in the game cases chart-own and chart-base.
add_executable(opga_command_chart_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/command_chart_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/command_chart_names.cpp")
target_include_directories(opga_command_chart_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_command_chart_tests PRIVATE cxx_std_20)
add_test(NAME opga_command_chart_tests COMMAND opga_command_chart_tests)
set_tests_properties(opga_command_chart_tests PROPERTIES TIMEOUT 60)

# The extended record and the mod save store (runtime/src/mods/extended_record.cpp, save_store.cpp;
# docs/mod-system-phase4.md step 5) on two fake records in guest memory with fake base bodies: every routed accessor
# with a vanilla id and an extended id, the three handlers, a nested call, the OnUnlock guard, the record 0 / 1 choice,
# the mirrors and the defaults; the store's text, commit, interrupted commit, newer format, missing mod, dropped
# snapshot, no-mod case and the round trip through LoadSave.
add_executable(opga_extended_record_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/extended_record_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/extended_record.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sanitiser.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/save_store.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_extended_record_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_extended_record_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_extended_record_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_extended_record_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_extended_record_tests COMMAND opga_extended_record_tests)
set_tests_properties(opga_extended_record_tests PROPERTIES TIMEOUT 60)

# The save sanitiser and load repair (runtime/src/mods/sanitiser.cpp; docs/mod-system-phase4.md step 6) on a fake
# record and card copy in guest memory: the field rows against projects/opga/tables.toml's [[record_field]] rows, each
# field kind with a fallback and with the empty value, vanilla values untouched, the live record unchanged, restore only
# where the fallback is still there, the load repair, the card-stamp mismatch and the store's [[sanitised]] items.
add_executable(opga_sanitiser_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/sanitiser_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sanitiser.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/extended_record.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/save_store.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_sanitiser_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_sanitiser_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_sanitiser_tests PRIVATE cxx_std_20)
target_compile_definitions(opga_sanitiser_tests PRIVATE
    OPGA_TABLES_TOML="${MKW_TEST_RUNTIME_DIR}/../projects/opga/tables.toml")
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_sanitiser_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_sanitiser_tests COMMAND opga_sanitiser_tests)
set_tests_properties(opga_sanitiser_tests PROPERTIES TIMEOUT 60)

# The text service (runtime/src/mods/text_service.cpp, docs/mod-system-phase3.md step 9): the label builder against the
# cheats-menu builder it was moved from (tests/cheats_labels_v1.*), the layout, the font's letters and refusals, lang/
# strings and their fallback, the key ranges, and the records it writes to mod RAM from a font in guest memory. With a
# file argument it compares an OPGA_TEST_TEXT_DUMP of a game run with the reference builder (tools/mods-check.mjs
# pause-item). It is built with the runtime library's floating-point flags (-O3 -ffast-math and the baseline CPU
# profile, cmake/RuntimeLibrary.cmake), so the reference builder here and the service in the game make the same float
# decisions.
add_executable(opga_text_service_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/text_service_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/tests/cheats_labels_v1.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/text_service.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_text_service_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_text_service_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_text_service_tests PRIVATE cxx_std_20)
target_compile_options(opga_text_service_tests PRIVATE -O3 -ffast-math -w)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
    target_compile_options(opga_text_service_tests PRIVATE -march=x86-64-${MKW_X86_CPU_PROFILE})
endif()
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_text_service_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_text_service_tests COMMAND opga_text_service_tests)
set_tests_properties(opga_text_service_tests PROPERTIES TIMEOUT 60)

# The sound service and the MusyX deferred pop fix (runtime/src/mods/adx_encoder.cpp, sound_service.cpp,
# src/hle/opga/sound_pop.h; docs/mod-system-phase3.md step 10): WAV parse, the resampler, the ADX coefficients, header and
# frames decoded with the test's own decoder (the SNR threshold from the disc's oga_bgm.afs entry 0 encoded again, when
# the extracted disc is there), the cues and the registry, the encode cache, the AFS append, Play on a fake player, and
# the pop fix on a fake guest (out-of-order releases). Built with the runtime library's floating-point flags, like the
# text service's tests, so the encoder's coefficients are the game build's.
add_executable(opga_sound_service_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/sound_service_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/adx_encoder.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sound_service.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/afs_writer.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/cache_file.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/composed_file.cpp")
target_include_directories(opga_sound_service_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_sound_service_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_definitions(opga_sound_service_tests PRIVATE "OPGA_TEST_DISC_FILES=\"${MKW_TEST_DISC_FILES}\"")
target_compile_features(opga_sound_service_tests PRIVATE cxx_std_20)
target_compile_options(opga_sound_service_tests PRIVATE -O3 -ffast-math -w)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
    target_compile_options(opga_sound_service_tests PRIVATE -march=x86-64-${MKW_X86_CPU_PROFILE})
endif()
add_test(NAME opga_sound_service_tests COMMAND opga_sound_service_tests)
set_tests_properties(opga_sound_service_tests PROPERTIES TIMEOUT 120)

# The callback thunk pool (runtime/src/mods/thunks.cpp, docs/mod-system-phase3.md step 2) against a fake function
# registry: index and address mapping, the 4,096 entries, allocation, release, exhaustion, a guest indirect call into
# typed and raw handlers, and the fatal report of a thunk nobody holds.
add_executable(opga_thunk_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/thunk_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/thunks.cpp")
target_include_directories(opga_thunk_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_thunk_tests PRIVATE cxx_std_20)
add_test(NAME opga_thunk_tests COMMAND opga_thunk_tests)
set_tests_properties(opga_thunk_tests PROPERTIES TIMEOUT 60)

# Stage slot providers 0-17 (runtime/src/mods/stage_slots.cpp, docs/mod-system-phase5.md steps 3, 4) on a fake stage.hooks copy
# with the real thunk pool and hub: thunks only in the provided slots, no write without a provider, unknown keys,
# exclusivity, vanilla() on a saved and on a null word (the null defaults of 6-17), the frame count, the script bindings.
add_executable(opga_stage_slots_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/stage_slots_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_slots.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/thunks.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_bindings.cpp")
target_include_directories(opga_stage_slots_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src"
    "${MKW_TEST_RUNTIME_DIR}/tests")
target_compile_features(opga_stage_slots_tests PRIVATE cxx_std_20)
add_test(NAME opga_stage_slots_tests COMMAND opga_stage_slots_tests)
set_tests_properties(opga_stage_slots_tests PROPERTIES TIMEOUT 60)

# Fighter special slots (runtime/src/mods/chara_special.cpp, docs/mod-system-phase6.md I12, step 11) on a fake
# character.special_hooks copy with the real thunk pool and hub: thunks only in the provided words, no write without a
# provider, unknown keys, exclusivity, vanilla() on a saved and on a null word, the frame count, the bindings; and the
# answers of the base-keyed switches (runtime/src/mods/chara_switches.cpp, I11).
add_executable(opga_chara_special_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/chara_special_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/chara_special.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/chara_switches.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/thunks.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_bindings.cpp")
target_include_directories(opga_chara_special_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src"
    "${MKW_TEST_RUNTIME_DIR}/tests")
target_compile_features(opga_chara_special_tests PRIVATE cxx_std_20)
add_test(NAME opga_chara_special_tests COMMAND opga_chara_special_tests)
set_tests_properties(opga_chara_special_tests PROPERTIES TIMEOUT 60)

# The item-effect side block (runtime/src/mods/item_effects.cpp, docs/mod-system-phase9.md L3, step 5) on plain guest
# memory with the real mod RAM arena: definitions, block lifetime, set / clear / countdown, the group "item", acts_as,
# the mirror bits, the acts_as counters.
add_executable(opga_item_effect_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/item_effect_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/item_effects.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_item_effect_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_item_effect_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_item_effect_tests PRIVATE cxx_std_20)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_item_effect_tests PRIVATE dbghelp)
endif()
add_test(NAME opga_item_effect_tests COMMAND opga_item_effect_tests)
set_tests_properties(opga_item_effect_tests PROPERTIES TIMEOUT 60)

# The RANDOM / VARIOUS draw of stage.random_pool (runtime/src/mods/stage_pool.cpp, docs/mod-system-phase5.md step 10):
# the game's bag rule bit for bit without extended stages, no repeat until both bags are empty, the weight of the two
# bags, a pool without vanilla stages, an empty pool.
add_executable(opga_stage_pool_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/stage_pool_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_pool.cpp")
target_include_directories(opga_stage_pool_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_compile_features(opga_stage_pool_tests PRIVATE cxx_std_20)
add_test(NAME opga_stage_pool_tests COMMAND opga_stage_pool_tests)
set_tests_properties(opga_stage_pool_tests PROPERTIES TIMEOUT 60)

# Gimmicks (runtime/src/mods/stage_gimmicks.cpp, docs/mod-system-phase5.md step 5) on fake guest memory with the real
# thunk pool, hub and stage slot writer: the gimmick files, the checks, one thunk per provided callback, the slot 0
# thunk of a gimmick stage, the registration after the base's Load (its words saved, the report notes), the search order
# of SetCallbacks 801252F4, the dispatch (object fields, vanilla(), init's answer, a null word, another stage), the
# bindings.
add_executable(opga_stage_gimmicks_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/stage_gimmicks_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_gimmicks.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_slots.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/thunks.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_bindings.cpp")
target_include_directories(opga_stage_gimmicks_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src"
    "${MKW_TEST_RUNTIME_DIR}/tests")
target_include_directories(opga_stage_gimmicks_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_stage_gimmicks_tests PRIVATE cxx_std_20)
add_test(NAME opga_stage_gimmicks_tests COMMAND opga_stage_gimmicks_tests)
set_tests_properties(opga_stage_gimmicks_tests PROPERTIES TIMEOUT 60)

# The hook point groups of the bundled mods (runtime/src/mods/points/*.cpp) and the bundled mod model-outline turned on
# and off, against a fake registry and guest call on real guest memory (docs/mod-system-phase0.md step 9).
set(MKW_MOD_POINT_SOURCES)
foreach(group IN ITEMS scene menu card battle fighter ai stage adventure gfx input heap fighter_param)
    list(APPEND MKW_MOD_POINT_SOURCES "${MKW_TEST_RUNTIME_DIR}/src/mods/points/${group}.cpp")
endforeach()
# stage.random_pool draws through mods/stage_pool.h (phase 5 step 10)
list(APPEND MKW_MOD_POINT_SOURCES "${MKW_TEST_RUNTIME_DIR}/src/mods/stage_pool.cpp")
# fighter.voice names the voice slots through mods/chara_voices.h (phase 6 step 9)
list(APPEND MKW_MOD_POINT_SOURCES "${MKW_TEST_RUNTIME_DIR}/src/mods/chara_voices.cpp")
add_executable(opga_mod_points_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/mod_points_tests.cpp"
    ${MKW_MOD_POINT_SOURCES}
    "${MKW_TEST_RUNTIME_DIR}/src/mods/bundled/model-outline.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/bundled/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_bindings.cpp"
    # select.stages reads stage.select_order through mods::tables::Resolve (phase 5 step 8)
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_mod_points_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src"
    "${MKW_TEST_RUNTIME_DIR}/tests"
    "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_mod_points_tests PRIVATE cxx_std_20)
if(WIN32)
    target_link_libraries(opga_mod_points_tests PRIVATE shell32 ole32 dbghelp)
endif()
add_test(NAME opga_mod_points_tests COMMAND opga_mod_points_tests)
target_link_libraries(opga_mod_points_tests PRIVATE Threads::Threads)

# The script API core (runtime/src/mods/script_api.cpp, mods/script_bindings.h; docs/mod-system-phase3.md step 5) on the
# test hub of opga_mod_points_tests (tests/mod_points_harness.h) and temporary mods: every hook kind from Luau with a
# C++ subscriber in tier order, provider vanilla() and overrides, list edits, writable and read-only fields, the scene
# bindings, opga.api, the pass-through after an error, the per-frame budget, opga.mem, opga.options, the action queue,
# the game fiber check and the host stack reserve; the menu lists for scripts with content/remove.toml's runtime owner
# (hidden_content.cpp; phase 3 step 7); opga.text and the scripted pause items (text_service.cpp, phase 3 step 9).
add_executable(opga_script_api_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/script_api_tests.cpp"
    ${MKW_MOD_POINT_SOURCES}
    "${MKW_TEST_RUNTIME_DIR}/src/mods/bundled/model-outline.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/bundled/registry.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hook_hub.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sites.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_bindings.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_api.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/save_store.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/hidden_content.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_host.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/options.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/text_service.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/text_points.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/script_sound.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/sound_service.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/adx_encoder.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/afs_writer.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/cache_file.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/composed_file.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/tables_relocation.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/mod_ram_test.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/loader.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/report.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/file_layers.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/manifest.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/version.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
    "${MKW_MEMORY_TEST_MAPPING_SOURCE}")
target_include_directories(opga_script_api_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/src"
    "${MKW_TEST_RUNTIME_DIR}/tests")
target_include_directories(opga_script_api_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_script_api_tests PRIVATE cxx_std_20)
target_link_libraries(opga_script_api_tests PRIVATE opga::luau Threads::Threads)
if(WIN32)
    target_link_libraries(opga_script_api_tests PRIVATE shell32 ole32 dbghelp advapi32)
endif()
add_test(NAME opga_script_api_tests COMMAND opga_script_api_tests)
set_tests_properties(opga_script_api_tests PROPERTIES TIMEOUT 60)

# Memory card bridge on aurora::card (GCI folder in a temporary directory). aurora's CARD sources are compiled in with
# the two core units they use (logging, io) instead of linking aurora_core, which carries the renderer.
if(TARGET aurora_card)
    get_target_property(_opga_card_sources aurora_card SOURCES)
    get_target_property(_opga_aurora_dir aurora_card SOURCE_DIR)
    list(TRANSFORM _opga_card_sources PREPEND "${_opga_aurora_dir}/")
    add_executable(opga_card_bridge_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/card_bridge_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/tests/card_bridge_aurora_stubs.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/card_bridge.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/memory.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/hle/storage/gc_di_regs.cpp"
        "${MKW_MEMORY_TEST_MAPPING_SOURCE}"
        ${_opga_card_sources}
        "${_opga_aurora_dir}/lib/logging.cpp"
        "${_opga_aurora_dir}/lib/io.cpp")
    target_include_directories(opga_card_bridge_tests PRIVATE
        "${MKW_TEST_RUNTIME_DIR}/include" "${_opga_aurora_dir}/include")
    target_compile_features(opga_card_bridge_tests PRIVATE cxx_std_20)
    target_compile_definitions(opga_card_bridge_tests PRIVATE TARGET_PC=1)
    target_link_libraries(opga_card_bridge_tests PRIVATE fmt::fmt ${AURORA_SDL3_TARGET} Threads::Threads)
    if(MKW_PLATFORM_WINDOWS)
        target_link_libraries(opga_card_bridge_tests PRIVATE dbghelp)
    endif()
    set_target_properties(opga_card_bridge_tests PROPERTIES UNITY_BUILD OFF)
    if(COMMAND aurora_copy_runtime_dlls)
        aurora_copy_runtime_dlls(opga_card_bridge_tests)
    endif()
    add_test(NAME opga_card_bridge_tests COMMAND opga_card_bridge_tests)
    set_tests_properties(opga_card_bridge_tests PROPERTIES TIMEOUT 60)
endif()

find_package(Threads REQUIRED)
target_link_libraries(opga_memory_access_tests PRIVATE Threads::Threads)
target_link_libraries(opga_mod_ram_tests PRIVATE Threads::Threads)
target_link_libraries(opga_text_service_tests PRIVATE Threads::Threads)
target_link_libraries(opga_thunk_tests PRIVATE Threads::Threads)
target_link_libraries(opga_runtime_config_tests PRIVATE Threads::Threads)

add_executable(opga_host_file_tests "${MKW_TEST_RUNTIME_DIR}/tests/host_file_tests.cpp")
target_include_directories(opga_host_file_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_compile_features(opga_host_file_tests PRIVATE cxx_std_17)
target_link_libraries(opga_host_file_tests PRIVATE Threads::Threads)
add_test(NAME opga_host_file_tests COMMAND opga_host_file_tests)

add_executable(opga_dvd_gamecube_tests "${MKW_TEST_RUNTIME_DIR}/tests/dvd_gamecube_tests.cpp")
target_include_directories(opga_dvd_gamecube_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
target_compile_features(opga_dvd_gamecube_tests PRIVATE cxx_std_17)
add_test(NAME opga_dvd_gamecube_tests COMMAND opga_dvd_gamecube_tests)

add_executable(opga_system_bridge_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/system_bridge_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/system_bridge.cpp")
target_include_directories(opga_system_bridge_tests BEFORE PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/tests/system_bridge_support"
    "${MKW_TEST_RUNTIME_DIR}/include"
    "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_system_bridge_tests PRIVATE cxx_std_20)
set_target_properties(opga_system_bridge_tests PROPERTIES UNITY_BUILD OFF)
add_test(NAME opga_system_bridge_tests COMMAND opga_system_bridge_tests)
if(MKW_PLATFORM_WINDOWS)
    add_executable(opga_host_file_recovery_tests "${MKW_TEST_RUNTIME_DIR}/tests/host_file_recovery_tests.cpp")
    target_include_directories(opga_host_file_recovery_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
    target_compile_features(opga_host_file_recovery_tests PRIVATE cxx_std_17)
    target_link_libraries(opga_host_file_recovery_tests PRIVATE advapi32)
    add_test(NAME opga_host_file_recovery_tests COMMAND opga_host_file_recovery_tests)
endif()

add_executable(opga_runtime_config_io_tests "${MKW_TEST_RUNTIME_DIR}/tests/runtime_config_io_tests.cpp")
target_include_directories(opga_runtime_config_io_tests PRIVATE
    "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_runtime_config_io_tests PRIVATE cxx_std_20)
target_link_libraries(opga_runtime_config_io_tests PRIVATE Threads::Threads)
add_test(NAME opga_runtime_config_io_tests COMMAND opga_runtime_config_io_tests)
if(MKW_PLATFORM_WINDOWS)
    target_link_libraries(opga_runtime_config_tests PRIVATE advapi32)
    target_link_libraries(opga_host_file_tests PRIVATE advapi32)
    target_link_libraries(opga_runtime_config_io_tests PRIVATE advapi32)
endif()

if(TARGET gx_fifo_tests)
    target_sources(gx_fifo_tests PRIVATE
        "${MKW_TEST_RUNTIME_DIR}/tests/gx_fifo_invalidation_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/tests/gx_direct_draw_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/hle/gx/gx_fifo.cpp")
    # Runtime headers include OPGA hooks as "hle/opga/..." (aurora_events.h: hitch_watch.h).
    # opga_gx_texture_binding_tests and opga_gx_sync_tests inherit these directories below.
    target_include_directories(gx_fifo_tests PRIVATE
        "${MKW_AURORA_DIR}/tests" "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src"
        "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
    target_compile_features(gx_fifo_tests PRIVATE cxx_std_20)
    set_target_properties(gx_fifo_tests PROPERTIES UNITY_BUILD OFF)
    if(MKW_PLATFORM_WINDOWS)
        target_link_libraries(gx_fifo_tests PRIVATE advapi32)
    endif()

    get_target_property(_mkw_gx_sources gx_fifo_tests SOURCES)
    get_target_property(_mkw_gx_source_dir gx_fifo_tests SOURCE_DIR)
    get_target_property(_mkw_gx_includes gx_fifo_tests INCLUDE_DIRECTORIES)
    get_target_property(_mkw_gx_links gx_fifo_tests LINK_LIBRARIES)
    set(_mkw_gx_encoder_sources)
    foreach(_mkw_gx_source IN LISTS _mkw_gx_sources)
        if(_mkw_gx_source MATCHES "(^|/)lib/")
            get_filename_component(_mkw_gx_absolute "${_mkw_gx_source}" ABSOLUTE
                BASE_DIR "${_mkw_gx_source_dir}")
            list(APPEND _mkw_gx_encoder_sources "${_mkw_gx_absolute}")
        endif()
    endforeach()

    add_executable(opga_gx_texture_binding_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/gx_texture_binding_tests.cpp"
        "${MKW_AURORA_DIR}/tests/gx_test_stubs.cpp"
        ${_mkw_gx_encoder_sources})
    add_executable(opga_gx_sync_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/gx_worker_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/tests/gx_copy_tests.cpp"
        "${MKW_AURORA_DIR}/tests/gx_test_stubs.cpp"
        ${_mkw_gx_encoder_sources})
    target_compile_definitions(opga_gx_sync_tests PRIVATE MKW_GX_COPY_TESTING=1)
    foreach(_mkw_gx_test IN ITEMS opga_gx_texture_binding_tests opga_gx_sync_tests)
        target_include_directories(${_mkw_gx_test} PRIVATE
            ${_mkw_gx_includes} "${MKW_TEST_RUNTIME_DIR}/tests")
        target_compile_definitions(${_mkw_gx_test} PRIVATE AURORA TARGET_PC=1)
        target_compile_features(${_mkw_gx_test} PRIVATE cxx_std_20)
        target_link_libraries(${_mkw_gx_test} PRIVATE ${_mkw_gx_links} Threads::Threads)
        set_target_properties(${_mkw_gx_test} PROPERTIES UNITY_BUILD OFF)
        aurora_copy_runtime_dlls(${_mkw_gx_test})
        add_test(NAME ${_mkw_gx_test} COMMAND ${_mkw_gx_test})
        set_tests_properties(${_mkw_gx_test} PROPERTIES TIMEOUT 120)
    endforeach()

    add_executable(opga_gx_dl_cache_tests "${MKW_TEST_RUNTIME_DIR}/tests/gx_dl_cache_tests.cpp")
    target_include_directories(opga_gx_dl_cache_tests PRIVATE
        "${MKW_TEST_RUNTIME_DIR}/include"
        "${MKW_TEST_RUNTIME_DIR}/src"
        "${MKW_TEST_RUNTIME_DIR}/third_party/toml11"
        "${MKW_AURORA_DIR}/include")
    target_compile_features(opga_gx_dl_cache_tests PRIVATE cxx_std_20)
    target_compile_definitions(opga_gx_dl_cache_tests PRIVATE AURORA TARGET_PC=1 NOMINMAX)
    target_link_libraries(opga_gx_dl_cache_tests PRIVATE xxHash::xxhash ${AURORA_SDL3_TARGET})
    set_target_properties(opga_gx_dl_cache_tests PROPERTIES UNITY_BUILD OFF)
    add_test(NAME opga_gx_dl_cache_tests COMMAND opga_gx_dl_cache_tests)
endif()

function(mkw_add_ax_mix_test target)
    add_executable(${target} "${MKW_TEST_RUNTIME_DIR}/tests/ax_mix_kernels_tests.cpp")
    target_include_directories(${target} PRIVATE
        "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src/hle/audio")
    target_compile_features(${target} PRIVATE cxx_std_17)
    set_target_properties(${target} PROPERTIES UNITY_BUILD OFF)
    if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
        add_test(NAME ${target} COMMAND ${target})
    endif()
endfunction()

mkw_add_ax_mix_test(opga_ax_mix_kernels_tests)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    target_compile_definitions(opga_ax_mix_kernels_tests PRIVATE MKW_AX_MIX_REQUIRE_NEON=1)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
    target_compile_options(opga_ax_mix_kernels_tests PRIVATE -march=x86-64-v2)
endif()

add_executable(opga_ax_gc_itd_tests "${MKW_TEST_RUNTIME_DIR}/tests/ax_gc_itd_tests.cpp")
target_include_directories(opga_ax_gc_itd_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/src/hle/audio")
target_compile_features(opga_ax_gc_itd_tests PRIVATE cxx_std_17)
set_target_properties(opga_ax_gc_itd_tests PROPERTIES UNITY_BUILD OFF)
add_test(NAME opga_ax_gc_itd_tests COMMAND opga_ax_gc_itd_tests)

add_executable(opga_audio_backend_ownership_tests "${MKW_TEST_RUNTIME_DIR}/tests/audio_backend_ownership_tests.cpp" "${MKW_TEST_RUNTIME_DIR}/src/audio_backend.cpp")
target_include_directories(opga_audio_backend_ownership_tests BEFORE PRIVATE "${MKW_TEST_RUNTIME_DIR}/tests/host_io" "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_compile_features(opga_audio_backend_ownership_tests PRIVATE cxx_std_20)
add_test(NAME opga_audio_backend_ownership_tests COMMAND opga_audio_backend_ownership_tests)
set_target_properties(opga_audio_backend_ownership_tests PROPERTIES UNITY_BUILD OFF)
add_test(NAME opga_windows_seh_order_tests COMMAND "${CMAKE_COMMAND}" "-DSEH_SOURCE=${MKW_TEST_RUNTIME_DIR}/src/main.cpp" -P "${MKW_TEST_RUNTIME_DIR}/tests/windows_seh_order_tests.cmake")

# HostContext deliberately keeps the platform-specific context primitive out
# of fiber_manager.cpp. Exercise the Linux libco handoff directly so future
# refactors cannot silently remove its headers, implementation, or link edge.
if(MKW_PLATFORM_LINUX)
    add_executable(opga_linux_host_context_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/host_context_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/host_context.cpp")
    target_include_directories(opga_linux_host_context_tests PRIVATE
        "${MKW_TEST_RUNTIME_DIR}/include"
        "${MKW_TEST_RUNTIME_DIR}/third_party/libco")
    target_compile_features(opga_linux_host_context_tests PRIVATE cxx_std_17)
    target_link_libraries(opga_linux_host_context_tests PRIVATE opga::libco)
    add_test(NAME opga_linux_host_context_tests COMMAND opga_linux_host_context_tests)
endif()

if(MKW_PLATFORM_WINDOWS)
    add_executable(opga_windows_host_context_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/host_context_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/host_context.cpp")
    target_include_directories(opga_windows_host_context_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
    target_compile_features(opga_windows_host_context_tests PRIVATE cxx_std_17)
    add_test(NAME opga_windows_host_context_tests COMMAND opga_windows_host_context_tests)
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
    # Probe at the base ISA, including OS support for AVX register state. Cross
    # builds execute target code only through a configured emulator.
    if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
        include(CheckCXXSourceRuns)
        include(CMakePushCheckState)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_FLAGS "-march=x86-64")
        check_cxx_source_runs([=[
            #include <cpuid.h>
            int main() {
                unsigned a, b, c, d;
                if (__get_cpuid_max(0, nullptr) < 7 ||
                    __get_cpuid_max(0x80000000u, nullptr) < 0x80000001u)
                    return 1;
                __cpuid_count(1, 0, a, b, c, d);
                // v2 plus FMA, MOVBE, XSAVE, OSXSAVE, AVX and F16C.
                const unsigned leaf1 = (1u << 0) | (1u << 9) | (1u << 12) |
                    (1u << 13) | (1u << 19) | (1u << 20) | (1u << 22) |
                    (1u << 23) | (1u << 26) | (1u << 27) | (1u << 28) | (1u << 29);
                if ((c & leaf1) != leaf1) return 1;
                __cpuid_count(7, 0, a, b, c, d);
                const unsigned leaf7 = (1u << 3) | (1u << 5) | (1u << 8);
                if ((b & leaf7) != leaf7) return 1;
                __cpuid_count(0x80000001u, 0, a, b, c, d);
                if ((c & 0x21u) != 0x21u) return 1; // LAHF-SAHF and LZCNT.
                __asm__ __volatile__("xgetbv" : "=a"(a), "=d"(d) : "c"(0));
                return (a & 0x6u) == 0x6u ? 0 : 1;
            }
        ]=] MKW_HOST_SUPPORTS_X86_V3)
        cmake_pop_check_state()
    endif()
    if((NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR) AND MKW_HOST_SUPPORTS_X86_V3)
        mkw_add_ax_mix_test(opga_ax_mix_kernels_v3_tests)
        target_compile_options(opga_ax_mix_kernels_v3_tests PRIVATE -march=x86-64-v3)
    endif()

    # Compile the same oracle cases for both paths. The v2 binary proves the
    # scalar fallback stays free of FMA; the v3 binary checks the existing
    # vector intrinsic path against the same strict result.
    foreach(profile IN ITEMS v2 v3)
        add_executable(opga_ppc_pair_fma_${profile}_tests
            "${MKW_TEST_RUNTIME_DIR}/tests/ppc_pair_fma_tests.cpp")
        target_include_directories(opga_ppc_pair_fma_${profile}_tests PRIVATE
            "${MKW_TEST_RUNTIME_DIR}/include")
        target_compile_features(opga_ppc_pair_fma_${profile}_tests PRIVATE cxx_std_17)
        target_compile_options(opga_ppc_pair_fma_${profile}_tests PRIVATE
            -march=x86-64-${profile} -fno-fast-math -ffp-contract=off)
        if((NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR) AND
           (profile STREQUAL "v2" OR MKW_HOST_SUPPORTS_X86_V3))
            add_test(NAME opga_ppc_pair_fma_${profile}_tests COMMAND opga_ppc_pair_fma_${profile}_tests)
        endif()
    endforeach()

    add_library(opga_cpu_baseline_v2_compile OBJECT
        "${MKW_TEST_RUNTIME_DIR}/src/host_cpu_baseline.cpp")
    target_compile_features(opga_cpu_baseline_v2_compile PRIVATE cxx_std_17)
    target_compile_definitions(opga_cpu_baseline_v2_compile PRIVATE MKW_X86_CPU_PROFILE_V2=1)
    target_compile_options(opga_cpu_baseline_v2_compile PRIVATE -march=x86-64-v2 -w)
endif()

if(MKW_PLATFORM_MACOS)
    # Exercise the public host-memory contracts separately from translated products.
    if(MKW_PLATFORM_MACOS_ARM64)
        # Apple Silicon's context ABI is implemented by the local assembly backend.
        enable_language(ASM)
        add_executable(opga_macos_context_abi_tests
            "${MKW_TEST_RUNTIME_DIR}/tests/macos_context_abi_tests.cpp"
            "${MKW_TEST_RUNTIME_DIR}/src/platform/macos/co_switch.S")
        target_compile_features(opga_macos_context_abi_tests PRIVATE cxx_std_17)
        add_test(NAME opga_macos_context_abi_tests COMMAND opga_macos_context_abi_tests)

        add_executable(opga_macos_host_context_tests
            "${MKW_TEST_RUNTIME_DIR}/tests/host_context_tests.cpp"
            "${MKW_TEST_RUNTIME_DIR}/src/host_context.cpp"
            "${MKW_TEST_RUNTIME_DIR}/src/platform/macos/co_switch.S")
        target_include_directories(opga_macos_host_context_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
    else()
        # Intel macOS follows the same System V AMD64 libco path as Linux.
        add_executable(opga_macos_host_context_tests
            "${MKW_TEST_RUNTIME_DIR}/tests/host_context_tests.cpp"
            "${MKW_TEST_RUNTIME_DIR}/src/host_context.cpp")
        target_include_directories(opga_macos_host_context_tests PRIVATE
            "${MKW_TEST_RUNTIME_DIR}/include"
            "${MKW_TEST_RUNTIME_DIR}/third_party/libco")
        target_link_libraries(opga_macos_host_context_tests PRIVATE opga::libco)
    endif()
    target_compile_features(opga_macos_host_context_tests PRIVATE cxx_std_17)
    add_test(NAME opga_macos_host_context_tests COMMAND opga_macos_host_context_tests)

    add_executable(opga_macos_guest_flat_memory_tests
        "${MKW_TEST_RUNTIME_DIR}/tests/macos_guest_flat_memory_tests.cpp"
        "${MKW_TEST_RUNTIME_DIR}/src/guest_flat_memory_macos.cpp")
    target_include_directories(opga_macos_guest_flat_memory_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include")
    target_compile_features(opga_macos_guest_flat_memory_tests PRIVATE cxx_std_17)
    add_test(NAME opga_macos_guest_flat_memory_tests COMMAND opga_macos_guest_flat_memory_tests)

endif()

# A test program must start from any shell or by a double click, not only with llvm-mingw's bin folder on PATH: link
# libc++ and libunwind statically. (SDL3.dll is copied beside the tests that import it, aurora_copy_runtime_dlls.)
if(MKW_PLATFORM_WINDOWS)
    get_directory_property(_mkw_test_targets BUILDSYSTEM_TARGETS)
    if(TARGET gx_fifo_tests)   # aurora's own tests
        get_target_property(_mkw_aurora_tests_dir gx_fifo_tests SOURCE_DIR)
        get_property(_mkw_aurora_tests DIRECTORY "${_mkw_aurora_tests_dir}" PROPERTY BUILDSYSTEM_TARGETS)
        list(APPEND _mkw_test_targets ${_mkw_aurora_tests})
    endif()
    foreach(_mkw_test IN LISTS _mkw_test_targets)
        if(_mkw_test MATCHES "_tests$" AND TARGET ${_mkw_test})
            get_target_property(_mkw_test_type ${_mkw_test} TYPE)
            if(_mkw_test_type STREQUAL "EXECUTABLE")
                target_link_options(${_mkw_test} PRIVATE -static)
            endif()
        endif()
    endforeach()
endif()

# The look of statuses and item effects (runtime/include/mods/status_look.h; docs/mod-system-phase9.md step 13) without
# the game: the tint priority, the flicker, the model parts, the mod models' numbers and battle.pac rows, the rules.
add_executable(opga_status_look_tests
    "${MKW_TEST_RUNTIME_DIR}/tests/status_look_tests.cpp"
    "${MKW_TEST_RUNTIME_DIR}/src/mods/status_look.cpp")
target_include_directories(opga_status_look_tests PRIVATE "${MKW_TEST_RUNTIME_DIR}/include" "${MKW_TEST_RUNTIME_DIR}/src")
target_include_directories(opga_status_look_tests SYSTEM PRIVATE "${MKW_TEST_RUNTIME_DIR}/third_party/toml11")
target_compile_features(opga_status_look_tests PRIVATE cxx_std_20)
add_test(NAME opga_status_look_tests COMMAND opga_status_look_tests)
set_tests_properties(opga_status_look_tests PROPERTIES TIMEOUT 60)
