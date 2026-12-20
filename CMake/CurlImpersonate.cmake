set(_impersonate_default OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_impersonate_default ON)
endif()
option(SCRIPTORIUM_CURL_IMPERSONATE "Build isolated curl-impersonate helper on Linux" ${_impersonate_default})
if(SCRIPTORIUM_CURL_IMPERSONATE)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "curl-impersonate helper currently requires Linux")
    endif()
    include(ExternalProject)
    set(SCRIPTORIUM_IMPERSONATE_PREFIX "${CMAKE_BINARY_DIR}/curl-impersonate")
    set(SCRIPTORIUM_IMPERSONATE_LIBRARY "${SCRIPTORIUM_IMPERSONATE_PREFIX}/lib/libcurl-impersonate.so")
    ExternalProject_Add(curl_impersonate_native
        GIT_REPOSITORY https://github.com/lexiforest/curl-impersonate.git
        GIT_TAG a30b3d8f82ba4f113563713dc6615b9cc3e0a61a
        UPDATE_DISCONNECTED TRUE
        CMAKE_ARGS
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_INSTALL_PREFIX=${SCRIPTORIUM_IMPERSONATE_PREFIX}
            -DCMAKE_INSTALL_LIBDIR=lib
            -DUSE_LIBIDN2=OFF
            -DSUBJOBS=4
            -DCURL_CA_BUNDLE=/etc/ssl/certs/ca-certificates.crt
            -DCURL_CA_PATH=/etc/ssl/certs
        BUILD_BYPRODUCTS "${SCRIPTORIUM_IMPERSONATE_LIBRARY}"
    )
    install(DIRECTORY "${SCRIPTORIUM_IMPERSONATE_PREFIX}/lib/"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/scriptorium"
        FILES_MATCHING PATTERN "libcurl-impersonate.so*")
    install(FILES "${CMAKE_BINARY_DIR}/curl_impersonate_native-prefix/src/curl_impersonate_native/LICENSE"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/scriptorium/licenses" RENAME curl-impersonate-LICENSE)
endif()
