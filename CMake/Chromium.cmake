# The official minimal archive includes the precompiled engine and CEF wrapper sources.
include(ExternalProject)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

set(SCRIPTORIUM_CEF_ARCHIVE "" CACHE FILEPATH "Use a local copy of the pinned CEF archive")
set(_cef_version "156.0.35+gee5e2fa+chromium-156.0.8078.149")
set(_cef_url "https://cef-builds.spotifycdn.com/cef_binary_${_cef_version}_linux64_minimal.tar.xz")
if(SCRIPTORIUM_CEF_ARCHIVE)
    set(_cef_url "${SCRIPTORIUM_CEF_ARCHIVE}")
endif()

ExternalProject_Add(scriptorium_cef_distribution
    URL "${_cef_url}"
    URL_HASH SHA256=97cfc0203daef493db706a177155d45ff086f6f34c6cf7dda9869c11f8cae663
    PREFIX "${CMAKE_BINARY_DIR}/cef"
    CONFIGURE_COMMAND ""
    BUILD_COMMAND ""
    INSTALL_COMMAND ""
    EXCLUDE_FROM_ALL TRUE
)

option(SCRIPTORIUM_CHROMIUM "Build the offscreen CEF renderer" ON)
if(SCRIPTORIUM_CHROMIUM)
    enable_language(C)
    include(FetchContent)
    FetchContent_Declare(cef_binary
        URL "${_cef_url}"
        URL_HASH SHA256=97cfc0203daef493db706a177155d45ff086f6f34c6cf7dda9869c11f8cae663)
    FetchContent_GetProperties(cef_binary)
    if(NOT cef_binary_POPULATED)
        FetchContent_Populate(cef_binary)
    endif()
    set(CEF_ROOT "${cef_binary_SOURCE_DIR}")
    list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
    find_package(CEF REQUIRED)
    add_subdirectory("${CEF_LIBCEF_DLL_WRAPPER_PATH}" cef-wrapper EXCLUDE_FROM_ALL)
    set(_cef_sources "${PROJECT_SOURCE_DIR}/Source/Retrieval/Chromium")
    find_package(jsoncpp CONFIG REQUIRED)
    find_package(LibXml2 CONFIG REQUIRED)
    find_package(spdlog CONFIG REQUIRED)
    add_executable(scriptorium_chromium
        "${PROJECT_SOURCE_DIR}/Source/Retrieval/RetrieverWire.cpp"
        "${_cef_sources}/ChromiumSubprocess.cpp"
        "${_cef_sources}/ChromiumRuntime.cpp"
        "${_cef_sources}/ChromiumClient.cpp")
    target_include_directories(scriptorium_chromium PRIVATE "${CEF_ROOT}" "${PROJECT_SOURCE_DIR}/Source")
    target_link_libraries(scriptorium_chromium PRIVATE spdlog::spdlog JsonCpp::JsonCpp LibXml2::LibXml2 libcef_dll_wrapper "${CEF_ROOT}/Release/libcef.so" ${CEF_STANDARD_LIBS})
    target_compile_definitions(scriptorium_chromium PRIVATE $<$<CONFIG:Debug>:SCRIPTORIUM_DEBUG_LOGGING>)
    set(SCRIPTORIUM_CHROMIUM_DIR "${CMAKE_BINARY_DIR}/cef-runtime")
    set_target_properties(scriptorium_chromium PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${SCRIPTORIUM_CHROMIUM_DIR}"
        BUILD_RPATH "\$ORIGIN"
        INSTALL_RPATH "\$ORIGIN")
    add_custom_command(TARGET scriptorium_chromium POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CEF_ROOT}/Release" "${SCRIPTORIUM_CHROMIUM_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CEF_ROOT}/Resources" "${SCRIPTORIUM_CHROMIUM_DIR}")
    install(TARGETS scriptorium_chromium RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/scriptorium/chromium")
    install(DIRECTORY "${CEF_ROOT}/Release/" "${CEF_ROOT}/Resources/"
        DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/scriptorium/chromium"
        PATTERN "chrome-sandbox" EXCLUDE)
    install(FILES "${CEF_ROOT}/LICENSE.txt" "${CEF_ROOT}/CREDITS.html"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/scriptorium/licenses/cef")
endif()
