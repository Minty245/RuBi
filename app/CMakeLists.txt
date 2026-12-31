# RuBi app (settings and headset install). Based on the Steam Link Pyrowave app.
#   Windows (MinGW or MSVC): RuBi.exe, a desktop window.
#   Linux: rubi_preview - offscreen preview harness for screenshots/tests (not shipped).
cmake_minimum_required(VERSION 3.16)
project(RuBiApp CXX C)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    find_package(Freetype REQUIRED)   # some Linux RmlUi builds do not pull it in themselves
endif()
find_package(RmlUi REQUIRED)

set(BACKENDS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/rmlui_backends)
set(COMMON_SRC src/settings_model.cpp src/ui.cpp ${BACKENDS}/RmlUi_Renderer_GL3.cpp)

if(WIN32)
    add_executable(RuBi WIN32 src/main_win32.cpp src/av1_support_win32.cpp ${COMMON_SRC} ${BACKENDS}/RmlUi_Platform_Win32.cpp app.rc)
    target_include_directories(RuBi PRIVATE ${BACKENDS} src)
    target_compile_definitions(RuBi PRIVATE NOMINMAX)
    target_link_libraries(RuBi PRIVATE RmlUi::RmlUi opengl32 shell32 imm32 dwmapi d3d11 dxgi)
    if(MINGW)
        target_link_options(RuBi PRIVATE -municode -static -static-libgcc -static-libstdc++)
    endif()
else()
    find_package(glfw3 REQUIRED)
    find_package(OpenGL REQUIRED)
    add_executable(rubi_preview src/main_preview.cpp ${COMMON_SRC} ${BACKENDS}/RmlUi_Platform_GLFW.cpp)
    target_include_directories(rubi_preview PRIVATE ${BACKENDS} src)
    target_link_libraries(rubi_preview PRIVATE RmlUi::RmlUi RmlUi::Debugger glfw OpenGL::GL ${CMAKE_DL_LIBS})
endif()
