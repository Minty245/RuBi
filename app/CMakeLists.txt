# Steam Link Full Colour app (settings and headset install). Based on the Steam Link Pyrowave app.
#   Windows (MinGW or MSVC): SteamLinkFullColour.exe, a desktop window.
#   Linux: slfc_preview - offscreen preview harness for screenshots/tests (not shipped).
cmake_minimum_required(VERSION 3.16)
project(SteamLinkFullColourApp CXX C)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    find_package(Freetype REQUIRED)   # some Linux RmlUi builds do not pull it in themselves
endif()
find_package(RmlUi REQUIRED)

set(BACKENDS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/rmlui_backends)
set(COMMON_SRC src/settings_model.cpp src/ui.cpp ${BACKENDS}/RmlUi_Renderer_GL3.cpp)

if(WIN32)
    add_executable(SteamLinkFullColour WIN32 src/main_win32.cpp ${COMMON_SRC} ${BACKENDS}/RmlUi_Platform_Win32.cpp app.rc)
    target_include_directories(SteamLinkFullColour PRIVATE ${BACKENDS} src)
    target_compile_definitions(SteamLinkFullColour PRIVATE NOMINMAX)
    target_link_libraries(SteamLinkFullColour PRIVATE RmlUi::RmlUi opengl32 shell32 imm32 dwmapi)
    if(MINGW)
        target_link_options(SteamLinkFullColour PRIVATE -municode -static -static-libgcc -static-libstdc++)
    endif()
else()
    find_package(glfw3 REQUIRED)
    find_package(OpenGL REQUIRED)
    add_executable(slfc_preview src/main_preview.cpp ${COMMON_SRC} ${BACKENDS}/RmlUi_Platform_GLFW.cpp)
    target_include_directories(slfc_preview PRIVATE ${BACKENDS} src)
    target_link_libraries(slfc_preview PRIVATE RmlUi::RmlUi RmlUi::Debugger glfw OpenGL::GL ${CMAKE_DL_LIBS})
endif()
