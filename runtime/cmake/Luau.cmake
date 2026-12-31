# Luau (runtime/third_party/luau, MIT; tag and commit in third_party/luau/UPSTREAM.txt), the script language of
# user mods (docs/mod-system-design.md 10.1, docs/mod-system-phase3.md F3 and step 4). Only Common, Ast, Bytecode,
# Compiler and VM are built: no CLI, tests, Analysis, Config, Require or CodeGen (no JIT), so no platform needs more
# than a C++17 compiler.
#
# One static library, opga_luau, built from source by every configuration: the products, the native prebuilt
# consumers (it is not part of the prebuilt package, like opga_platform) and the platform tests. It is its own target
# outside the runtime's unity groups, with upstream's own flags: warnings off (-w), no -ffast-math (Luau relies on
# IEEE NaN and infinity semantics), and -fno-math-errno as upstream's CMakeLists sets for non-MSVC compilers.
# runtime/third_party/ is covered by the third-party source fingerprint of the native prebuilt package
# (launcher/NativeBuildFlags.ps1 Get-OpgaThirdPartySourceFingerprint), so a Luau update invalidates it.

set(MKW_LUAU_DIR "${CMAKE_CURRENT_LIST_DIR}/../third_party/luau")
get_filename_component(MKW_LUAU_DIR "${MKW_LUAU_DIR}" ABSOLUTE)

file(GLOB MKW_LUAU_SOURCES CONFIGURE_DEPENDS
    "${MKW_LUAU_DIR}/Common/src/*.cpp"
    "${MKW_LUAU_DIR}/Ast/src/*.cpp"
    "${MKW_LUAU_DIR}/Bytecode/src/*.cpp"
    "${MKW_LUAU_DIR}/Compiler/src/*.cpp"
    "${MKW_LUAU_DIR}/VM/src/*.cpp")
if(NOT MKW_LUAU_SOURCES)
    message(FATAL_ERROR "Luau sources are missing under ${MKW_LUAU_DIR}")
endif()

add_library(opga_luau STATIC ${MKW_LUAU_SOURCES})
add_library(opga::luau ALIAS opga_luau)
# lua.h / lualib.h (VM) and luacode.h (Compiler) are the embedding API; Common holds the headers both include.
target_include_directories(opga_luau SYSTEM PUBLIC
    "${MKW_LUAU_DIR}/VM/include"
    "${MKW_LUAU_DIR}/Compiler/include"
    "${MKW_LUAU_DIR}/Common/include")
target_include_directories(opga_luau PRIVATE
    "${MKW_LUAU_DIR}/Ast/include"
    "${MKW_LUAU_DIR}/Bytecode/include")
target_compile_features(opga_luau PUBLIC cxx_std_17)
set_target_properties(opga_luau PROPERTIES
    UNITY_BUILD OFF
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
target_compile_options(opga_luau PRIVATE -w -fno-math-errno)
if(WIN32)
    # Common/src/TimeTrace.cpp and VM/src/lperf.cpp include <windows.h>.
    target_compile_definitions(opga_luau PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
