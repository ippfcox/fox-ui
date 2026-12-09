set(TARGET fox)

list(APPEND SRCS
    # context/
    context/ui_context.cpp
    # core/
    core/runtime_resource.cpp
    core/runtime_state.cpp
    # font
    font/font.cpp
    font/font_data.cpp
    font/font_manager.cpp
    lvgl/font/lvgl_font_backend.cpp
    lvgl/font/lvgl_font_resource.cpp
    lvgl/font/lvgl_font_access.cpp
    # widget/
    widget/widget.cpp
    widget/container.cpp
    widget/label.cpp
    widget/screen.cpp
    widget/screen_manager.cpp
    lvgl/widget/lvgl_widget_backend.cpp
    lvgl/widget/lvgl_widget_access.cpp
)

add_library(${TARGET} ${SRCS})

target_link_libraries(${TARGET}
    PUBLIC
    lvgl
)

target_include_directories(${TARGET}
    PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../3rdparty/lvgl/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../config
)

