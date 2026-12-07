set(TARGET FoxUI-Test-Widget-Test2)

list(APPEND SRCS
    test.cpp
)

add_executable(${TARGET} ${SRCS})

target_include_directories(${TARGET}
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../src
)

# Label 测试用仓库自带的 TTF 创建真实的 freetype 字体资源
target_compile_definitions(${TARGET}
    PRIVATE
    FOX_TEST_MATERIAL_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../../src/material/font"
)

target_link_libraries(${TARGET}
    PRIVATE
    fox
    GTest::gtest_main
)
