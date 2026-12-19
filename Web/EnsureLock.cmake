# Bootstrap a missing lockfile once. Subsequent builds always use npm ci.
set(WEB_DIR "${CMAKE_CURRENT_LIST_DIR}")
if(EXISTS "${WEB_DIR}/package-lock.json")
    return()
endif()

find_program(NPM_EXECUTABLE NAMES npm REQUIRED)
message(STATUS "Web/package-lock.json is missing; resolving initial npm dependencies")
execute_process(
    COMMAND "${NPM_EXECUTABLE}" install --package-lock-only --ignore-scripts
    WORKING_DIRECTORY "${WEB_DIR}"
    RESULT_VARIABLE NPM_RESULT
)
if(NOT NPM_RESULT STREQUAL "0" OR NOT EXISTS "${WEB_DIR}/package-lock.json")
    message(FATAL_ERROR
        "Could not generate Web/package-lock.json. Check npm registry connectivity "
        "and retry (npm --prefix Web install --package-lock-only)."
    )
endif()
message(STATUS "Generated Web/package-lock.json; commit it for reproducible builds")
