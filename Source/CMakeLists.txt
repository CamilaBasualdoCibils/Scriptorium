find_package(Drogon CONFIG REQUIRED)
find_package(tomlplusplus CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)

add_library(scriptorium_storage STATIC
    Configuration.cpp
    Persistence/DatabaseService.cpp
    Persistence/SourceSettingsRepository.cpp
    Persistence/ContentStore/FilesystemContentStore.cpp
)
target_include_directories(scriptorium_storage PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(scriptorium_storage
    PUBLIC Drogon::Drogon spdlog::spdlog
    PRIVATE tomlplusplus::tomlplusplus OpenSSL::Crypto
)

add_executable(scriptorium Main.cpp Server/SourceSettingsController.cpp Settings/SourceSettingsService.cpp
    Server/InferenceSettingsController.cpp Settings/InferenceProviderSettings.cpp)
target_link_libraries(scriptorium PRIVATE scriptorium_storage)
set_target_properties(scriptorium PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
target_compile_definitions(scriptorium PRIVATE
    $<$<CONFIG:Release>:SCRIPTORIUM_REQUIRE_WEB>
)
install(TARGETS scriptorium RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
