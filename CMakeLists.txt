cmake_minimum_required(VERSION 3.20)
project(TCClone LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(TCClone WIN32
    src/main.cpp
    src/util.cpp
    src/settings.cpp
    src/dialogs.cpp
    src/zip.cpp
    src/fileops.cpp
    src/ftp.cpp
    src/plugins.cpp
    src/bars.cpp
    src/panel.cpp
    res/app.rc
)

target_compile_definitions(TCClone PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(TCClone PRIVATE /W4 /permissive- /utf-8 /EHsc)
target_link_libraries(TCClone PRIVATE
    user32 gdi32 comctl32 shell32 shlwapi ole32 uuid uxtheme bcrypt wininet gdiplus netapi32 mpr
)

if (MSVC)
    target_compile_options(TCClone PRIVATE /MP)
endif()

# Copy the default button bar definitions next to the executable
add_custom_command(TARGET TCClone POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/data/default.bar"
        "${CMAKE_CURRENT_SOURCE_DIR}/data/vertical.bar"
        $<TARGET_FILE_DIR:TCClone>
)

# Copy icon library if it sits in the parent (source) tree.
add_custom_command(TARGET TCClone POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/../WCMICONS.DLL"
        $<TARGET_FILE_DIR:TCClone>
)
