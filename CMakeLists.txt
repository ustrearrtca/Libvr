cmake_minimum_required(VERSION 3.22)
project(vrmenu)
set(CMAKE_CXX_STANDARD 17)

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/imgui)
add_definitions(-DIMGUI_IMPL_OPENGL_ES3)

add_library(vrmenu SHARED
    vrmenu.cpp
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)

target_include_directories(vrmenu PRIVATE ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_link_libraries(vrmenu GLESv3 log android)
target_link_options(vrmenu PRIVATE -Wl,-z,max-page-size=16384)
