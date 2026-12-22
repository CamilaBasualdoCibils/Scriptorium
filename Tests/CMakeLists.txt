find_package(Threads REQUIRED)

foreach(test IN ITEMS ContentStore Configuration Database Search)
    add_executable(scriptorium_test_${test} ${test}Tests.cpp)
    target_link_libraries(scriptorium_test_${test} PRIVATE scriptorium_storage Threads::Threads)
    if(test STREQUAL "Search")
        target_sources(scriptorium_test_Search PRIVATE "${PROJECT_SOURCE_DIR}/Source/Server/SearchController.cpp")
        target_link_libraries(scriptorium_test_Search PRIVATE scriptorium_discovery)
    endif()
    if(test STREQUAL "Configuration" OR test STREQUAL "Search")
        add_test(NAME ${test} COMMAND scriptorium_test_${test} "${PROJECT_SOURCE_DIR}")
    else()
        add_test(NAME ${test} COMMAND scriptorium_test_${test})
    endif()
    set_tests_properties(${test} PROPERTIES TIMEOUT 120)
endforeach()

add_executable(scriptorium_test_RedditDiscovery RedditDiscoveryTests.cpp
    "${PROJECT_SOURCE_DIR}/Source/Server/InferenceSettingsController.cpp"
    "${PROJECT_SOURCE_DIR}/Source/Settings/InferenceProviderSettings.cpp"
)
target_link_libraries(scriptorium_test_RedditDiscovery PRIVATE scriptorium_storage scriptorium_discovery Threads::Threads)
add_test(NAME RedditDiscovery COMMAND scriptorium_test_RedditDiscovery)
add_test(NAME GroupingCollisionExpectedFailure COMMAND scriptorium_test_RedditDiscovery known-collision)
set_tests_properties(RedditDiscovery GroupingCollisionExpectedFailure PROPERTIES TIMEOUT 120)
set_tests_properties(GroupingCollisionExpectedFailure PROPERTIES WILL_FAIL TRUE LABELS "known-expected-failure")

add_executable(scriptorium_test_Retrieval RetrievalTests.cpp)
target_link_libraries(scriptorium_test_Retrieval PRIVATE scriptorium_discovery Threads::Threads)
add_test(NAME Retrieval COMMAND scriptorium_test_Retrieval)
set_tests_properties(Retrieval PROPERTIES TIMEOUT 120)

if(SCRIPTORIUM_CURL_IMPERSONATE)
    add_test(NAME RetrievalBothBackends COMMAND scriptorium_test_Retrieval both)
    set_tests_properties(RetrievalBothBackends PROPERTIES TIMEOUT 120)
endif()

if(TARGET scriptorium_chromium)
    add_test(NAME RetrievalChromium COMMAND scriptorium_test_Retrieval chromium)
    set_tests_properties(RetrievalChromium PROPERTIES TIMEOUT 60)
endif()

add_executable(scriptorium_test_Catalog CatalogTests.cpp
    "${PROJECT_SOURCE_DIR}/Source/Catalog/ImportService.cpp"
    "${PROJECT_SOURCE_DIR}/Source/Catalog/ImportProvider.cpp"
    "${PROJECT_SOURCE_DIR}/Source/Server/CatalogController.cpp"
)
target_link_libraries(scriptorium_test_Catalog PRIVATE scriptorium_storage scriptorium_discovery Threads::Threads)
add_test(NAME Catalog COMMAND scriptorium_test_Catalog "${PROJECT_SOURCE_DIR}")
set_tests_properties(Catalog PROPERTIES TIMEOUT 120)
