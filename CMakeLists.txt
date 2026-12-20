cmake_minimum_required(VERSION 3.21)
project(Scriptorium VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CTest)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Run npm in the build tree so separate presets never share mutable node_modules.
set(WEB_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Web")
set(WEB_BUILD_DIR "${CMAKE_CURRENT_BINARY_DIR}/web-build")
set(WEB_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/share/scriptorium/web")
set(WEB_ALL)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(WEB_ALL ALL)
endif()

add_custom_target(web ${WEB_ALL}
    COMMAND "${CMAKE_COMMAND}" -P "${WEB_SOURCE_DIR}/EnsureLock.cmake"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${WEB_BUILD_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${WEB_BUILD_DIR}/src"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WEB_SOURCE_DIR}/src" "${WEB_BUILD_DIR}/src"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${WEB_SOURCE_DIR}/package.json"
        "${WEB_SOURCE_DIR}/package-lock.json"
        "${WEB_SOURCE_DIR}/index.html"
        "${WEB_SOURCE_DIR}/vite.config.ts"
        "${WEB_SOURCE_DIR}/tsconfig.json"
        "${WEB_BUILD_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${WEB_BUILD_DIR}" npm ci
    COMMAND "${CMAKE_COMMAND}" -E chdir "${WEB_BUILD_DIR}" npm run build -- --outDir "${WEB_OUTPUT_DIR}" --emptyOutDir
    USES_TERMINAL
    VERBATIM
)
# Fail before installing any files if the production frontend was not built.
install(CODE "
    if(NOT EXISTS \"${WEB_OUTPUT_DIR}/index.html\" OR NOT IS_DIRECTORY \"${WEB_OUTPUT_DIR}/assets\")
        message(FATAL_ERROR \"Production frontend missing. Build the web target successfully before installing.\")
    endif()
")
install(DIRECTORY "${WEB_OUTPUT_DIR}/" DESTINATION "${CMAKE_INSTALL_DATADIR}/scriptorium/web")
configure_file(config.toml "${CMAKE_CURRENT_BINARY_DIR}/share/scriptorium/config.toml" COPYONLY)
install(FILES config.toml DESTINATION "${CMAKE_INSTALL_DATADIR}/scriptorium")
include(CMake/CurlImpersonate.cmake)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
    include(CMake/Chromium.cmake)
endif()
add_subdirectory(Source)
if(BUILD_TESTING)
    add_subdirectory(Tests)
endif()

add_custom_target(docker-image
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/Docker/build.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    USES_TERMINAL
    VERBATIM
)
