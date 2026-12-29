cmake_minimum_required(VERSION 3.16)
project(medias_downloader_gtk LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
pkg_check_modules(SOUP3 REQUIRED IMPORTED_TARGET libsoup-3.0)
pkg_check_modules(JSONGLIB REQUIRED IMPORTED_TARGET json-glib-1.0)

find_program(GLIB_COMPILE_RESOURCES glib-compile-resources REQUIRED)

set(GRESOURCE_C "${CMAKE_CURRENT_BINARY_DIR}/resources.c")

add_custom_command(
    OUTPUT "${GRESOURCE_C}"
    COMMAND "${GLIB_COMPILE_RESOURCES}"
            --target=resources.c.tmp
            --sourcedir=.
            --generate-source
            resources.gresource.xml
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/resources.c.tmp"
            "${GRESOURCE_C}"
    COMMAND "${CMAKE_COMMAND}" -E rm -f
            "${CMAKE_CURRENT_SOURCE_DIR}/resources.c.tmp"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources.gresource.xml" "${CMAKE_CURRENT_SOURCE_DIR}/icon.png"
    VERBATIM
)

add_executable(medias_downloader_gtk
    main_gtk.cpp
    "${GRESOURCE_C}"
)

target_link_libraries(medias_downloader_gtk PRIVATE
    PkgConfig::GTK4
    PkgConfig::SOUP3
    PkgConfig::JSONGLIB
)
