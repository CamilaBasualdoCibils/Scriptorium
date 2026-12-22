find_package(Drogon CONFIG REQUIRED)
find_package(tomlplusplus CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(LibXml2 CONFIG REQUIRED)
find_package(CURL CONFIG REQUIRED)
find_package(boost_uuid CONFIG REQUIRED)

add_library(scriptorium_storage STATIC
    Configuration.cpp
    Persistence/DatabaseService.cpp
    Persistence/CatalogRepository.cpp
    Catalog/PublicationMetadata.cpp
    Persistence/SourceSettingsRepository.cpp
    Persistence/ContentStore/FilesystemContentStore.cpp
)
target_include_directories(scriptorium_storage PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(scriptorium_storage
    PUBLIC Drogon::Drogon spdlog::spdlog Boost::uuid
    PRIVATE tomlplusplus::tomlplusplus OpenSSL::Crypto
)

add_library(scriptorium_discovery STATIC
    Discovery/Search.cpp
    Interactions/HumanInteractionManager.cpp
    Retrieval/Retriever.cpp
    Retrieval/RobotsPolicyService.cpp
    Retrieval/Chromium/ChromiumRetriever.cpp
    Retrieval/CurlRetriever.cpp
    Retrieval/CurlImpersonateRetriever.cpp
    Retrieval/RetrieverWire.cpp
    Inference/Analysis.cpp
    Inference/OllamaSearch.cpp
    Providers/Reddit/RedditTransport.cpp
    Providers/Reddit/RedditDevvitClient.cpp
    Providers/Reddit/RedditWebParser.cpp
    Providers/Reddit/RedditStory.cpp
    Discovery/Reddit/RedditSearch.cpp
    Discovery/Reddit/RedditSearchTransport.cpp
    Discovery/RoyalRoad/RoyalRoadDiscovery.cpp
    Discovery/Reddit/RedditDiscovery.cpp
    Discovery/RoyalRoad/RoyalRoadSearchParser.cpp
    Providers/Ao3/Ao3SourceProvider.cpp
    Providers/RoyalRoad/RoyalRoadSourceProvider.cpp
)
target_include_directories(scriptorium_discovery PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(scriptorium_discovery PUBLIC Drogon::Drogon spdlog::spdlog PRIVATE LibXml2::LibXml2 CURL::libcurl OpenSSL::Crypto)

if(TARGET scriptorium_chromium)
    add_dependencies(scriptorium_discovery scriptorium_chromium)
    target_compile_definitions(scriptorium_discovery PRIVATE
        SCRIPTORIUM_CHROMIUM
        SCRIPTORIUM_CHROMIUM_BUILD="${SCRIPTORIUM_CHROMIUM_DIR}/scriptorium_chromium"
        SCRIPTORIUM_CHROMIUM_INSTALL="${CMAKE_INSTALL_LIBEXECDIR}/scriptorium/chromium/scriptorium_chromium")
endif()

add_executable(scriptorium Main.cpp Server/SourceSettingsController.cpp Settings/SourceSettingsService.cpp
    Server/InferenceSettingsController.cpp Settings/InferenceProviderSettings.cpp Server/SearchController.cpp Server/InteractionController.cpp
    Server/CatalogController.cpp Catalog/ImportService.cpp
    Catalog/ImportProvider.cpp)
target_link_libraries(scriptorium PRIVATE scriptorium_storage scriptorium_discovery)
set_target_properties(scriptorium PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
target_compile_definitions(scriptorium PRIVATE
    $<$<CONFIG:Debug>:SCRIPTORIUM_DEBUG_LOGGING>
    $<$<CONFIG:Release>:SCRIPTORIUM_REQUIRE_WEB>
)
install(TARGETS scriptorium RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")


if(SCRIPTORIUM_CURL_IMPERSONATE)
    find_package(jsoncpp CONFIG REQUIRED)
    add_executable(scriptorium_curl_impersonate
        Retrieval/CurlImpersonateHelper.cpp
        Retrieval/CurlImpersonateRetriever.cpp
        Retrieval/Retriever.cpp
        Retrieval/RetrieverWire.cpp
        Retrieval/CurlRetriever.cpp
    )
    target_include_directories(scriptorium_curl_impersonate PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    # Use the fork's headers and shared library only in this private process.
    target_include_directories(scriptorium_curl_impersonate BEFORE PRIVATE "${SCRIPTORIUM_IMPERSONATE_PREFIX}/include")
    target_link_libraries(scriptorium_curl_impersonate PRIVATE
        "${SCRIPTORIUM_IMPERSONATE_LIBRARY}" JsonCpp::JsonCpp spdlog::spdlog)
    target_compile_definitions(scriptorium_curl_impersonate PRIVATE SCRIPTORIUM_IMPERSONATE_HELPER
        $<$<CONFIG:Debug>:SCRIPTORIUM_DEBUG_LOGGING>)
    set_target_properties(scriptorium_curl_impersonate PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        BUILD_RPATH "${SCRIPTORIUM_IMPERSONATE_PREFIX}/lib"
        INSTALL_RPATH "$ORIGIN/../../${CMAKE_INSTALL_LIBDIR}/scriptorium")
    add_dependencies(scriptorium_curl_impersonate curl_impersonate_native)
    add_dependencies(scriptorium_discovery scriptorium_curl_impersonate)
    target_compile_definitions(scriptorium_discovery PRIVATE
        SCRIPTORIUM_CURL_IMPERSONATE
        SCRIPTORIUM_IMPERSONATE_BUILD_LIBRARY="${SCRIPTORIUM_IMPERSONATE_LIBRARY}"
        SCRIPTORIUM_IMPERSONATE_INSTALL_LIBRARY="${CMAKE_INSTALL_LIBDIR}/scriptorium/libcurl-impersonate.so"
        SCRIPTORIUM_IMPERSONATE_BUILD_HELPER="${CMAKE_BINARY_DIR}/bin/scriptorium_curl_impersonate"
        SCRIPTORIUM_IMPERSONATE_INSTALL_HELPER="${CMAKE_INSTALL_LIBEXECDIR}/scriptorium/scriptorium_curl_impersonate"
    )
    install(TARGETS scriptorium_curl_impersonate RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/scriptorium")
endif()
