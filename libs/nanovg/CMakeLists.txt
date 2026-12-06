project(nanovg VERSION 0.0.0 LANGUAGES CXX)

add_library(${PROJECT_NAME}
        src/nanovg.c
        )

target_include_directories(${PROJECT_NAME} PUBLIC .)
target_include_directories(${PROJECT_NAME} PRIVATE nanovg)

# let stb_image open non-ASCII UTF-8 paths on windows (via _wfopen) for nvgCreateImage()
target_compile_definitions(${PROJECT_NAME} PRIVATE STBI_WINDOWS_UTF8)

add_library(bespoke::${PROJECT_NAME} ALIAS ${PROJECT_NAME})