cmake_minimum_required(VERSION 3.22)

# Version stamped into the plugin bundles (JucePlugin_VersionString / Info.plist).
# CI passes the release tag via -DWAIVES_VERSION=X.Y.Z. Local builds resolve the
# latest clean vMAJOR.MINOR.PATCH tag reachable from HEAD; before the first such
# tag they fall back to 0.0.0.
set(WAIVES_VERSION "0.0.0" CACHE STRING "Plugin version (MAJOR.MINOR.PATCH)")

if(WAIVES_VERSION VERSION_EQUAL "0.0.0")
    find_package(Git QUIET)
    if(GIT_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --abbrev=0
                    --match "v[0-9]*.[0-9]*.[0-9]*"
                    --exclude "v[0-9]*.[0-9]*.[0-9]*-*"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _waives_tag
            RESULT_VARIABLE _waives_git_rc
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
        if(_waives_git_rc EQUAL 0
                AND _waives_tag MATCHES "^v([0-9]+\\.[0-9]+\\.[0-9]+)$")
            set(WAIVES_VERSION "${CMAKE_MATCH_1}")
        endif()
    endif()
endif()

if(NOT WAIVES_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR
        "WAIVES_VERSION must be MAJOR.MINOR.PATCH, got '${WAIVES_VERSION}'")
endif()

project(Waives VERSION ${WAIVES_VERSION} LANGUAGES C CXX)

# JUCE's CMake support looks pkg-config up itself; doing it here first turns a
# cryptic failure inside JUCE into an actionable message.
if(UNIX AND NOT APPLE)
    # find_package honours a PKG_CONFIG environment variable and caches the
    # result for JUCE's own find_package(PkgConfig) call later on.
    find_package(PkgConfig QUIET)
    if(NOT PKG_CONFIG_FOUND)
        message(FATAL_ERROR
            "pkg-config was not found, but JUCE requires it on Linux.\n"
            "  Debian/Ubuntu : sudo apt install pkg-config\n"
            "  Fedora        : sudo dnf install pkgconf-pkg-config\n"
            "  Arch          : sudo pacman -S pkgconf\n"
            "Install it, then re-run CMake from an empty build directory.")
    endif()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(WAIVES_BUILD_CLAP "Build the CLAP format" ON)
option(WAIVES_BUILD_TESTS "Build the headless processor tests" ON)
option(WAIVES_BUILD_BENCHMARKS "Build the manual benchmark executables" ON)
set(WAIVES_ONLY_PLUGINS "" CACHE STRING
    "Semicolon-separated plugins to configure; empty configures every plugin")

# Precompiled juceheaders are convenient for a single-target sketch. A mono-repo
# with several plugins needs per-target module graphs so that a Standalone and a
# VST3 don't share a global `#define JucePlugin_Build_Standalone 1`.
set(JUCE_ENABLE_MODULE_SOURCE_GROUPS ON CACHE BOOL "" FORCE)

include(cmake/Dependencies.cmake)
include(cmake/WaivesPlugin.cmake)

enable_testing()

# Every plugin directory under plugins/ that contains a CMakeLists.txt is built.
# Adding a plugin means adding plugins/<Name>/; no central list to update.
file(GLOB waives_manifests CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins/*/CMakeLists.txt")
set(WAIVES_PLUGINS "")
foreach(manifest IN LISTS waives_manifests)
    get_filename_component(plugin_dir "${manifest}" DIRECTORY)
    get_filename_component(plugin "${plugin_dir}" NAME)
    list(APPEND WAIVES_PLUGINS "${plugin}")
endforeach()
list(SORT WAIVES_PLUGINS)

# CI builds one plugin per job. Filtering at configure time keeps the other
# plugins' targets out of the build graph entirely; an empty value keeps the
# local default of building everything.
if(WAIVES_ONLY_PLUGINS)
    foreach(requested IN LISTS WAIVES_ONLY_PLUGINS)
        if(NOT requested IN_LIST WAIVES_PLUGINS)
            message(FATAL_ERROR
                "WAIVES_ONLY_PLUGINS names '${requested}', but there is no "
                "plugins/${requested}/CMakeLists.txt")
        endif()
    endforeach()

    set(WAIVES_PLUGINS ${WAIVES_ONLY_PLUGINS})
    list(SORT WAIVES_PLUGINS)
endif()

foreach(plugin IN LISTS WAIVES_PLUGINS)
    add_subdirectory("plugins/${plugin}")
endforeach()
