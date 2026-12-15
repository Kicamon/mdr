cmake_minimum_required(VERSION 3.20)
project(markread VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Svg Network)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CMARK REQUIRED IMPORTED_TARGET libcmark-gfm)
find_library(CMARK_EXTENSIONS NAMES cmark-gfm-extensions REQUIRED)
pkg_check_modules(GUMBO REQUIRED IMPORTED_TARGET gumbo)
pkg_check_modules(TS REQUIRED IMPORTED_TARGET tree-sitter)
pkg_check_modules(TS_C REQUIRED IMPORTED_TARGET tree-sitter-c)

add_library(reader STATIC
    src/MarkdownDocument.cpp
    src/MarkdownParser.cpp
    src/Html.cpp
    src/SourceIndex.cpp
    src/IpcServer.cpp
    src/IpcClient.cpp
    src/TyporaInline.cpp
    src/StatusLine.cpp
    src/DesignSystem.cpp
    src/syntax/CodeHighlighter.cpp
    src/images/ImageManager.cpp
    src/math/MathRenderer.cpp
    src/LayoutEngine.cpp
    src/RenderEngine.cpp
    src/MarkdownView.cpp
    src/MainWindow.cpp
)
target_include_directories(reader PUBLIC src)
target_link_libraries(reader PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg Qt6::Network
    PRIVATE PkgConfig::CMARK ${CMARK_EXTENSIONS} PkgConfig::GUMBO PkgConfig::TS PkgConfig::TS_C)
target_compile_options(reader PRIVATE -Wall -Wextra -Wpedantic)

# Qt's standard image plugins do not always include an AVIF decoder.
pkg_check_modules(AVIF QUIET IMPORTED_TARGET libavif>=1.0)
if(AVIF_FOUND)
    target_link_libraries(reader PRIVATE PkgConfig::AVIF)
    target_compile_definitions(reader PRIVATE HAVE_LIBAVIF)
endif()

# Only link native grammars found at build time. Never load plugins from a document.
foreach(lang IN ITEMS cpp lua python javascript typescript json rust go bash)
    pkg_check_modules(TS_${lang} QUIET IMPORTED_TARGET tree-sitter-${lang})
    if(TS_${lang}_FOUND)
        target_link_libraries(reader PRIVATE PkgConfig::TS_${lang})
        target_compile_definitions(reader PRIVATE HAVE_TS_${lang})
    endif()
endforeach()

add_executable(mdr src/main.cpp)
target_link_libraries(mdr PRIVATE reader)
install(TARGETS mdr RUNTIME DESTINATION bin)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(reader-tests tests/ReaderTests.cpp)
    add_dependencies(reader-tests mdr)
    target_link_libraries(reader-tests PRIVATE reader Qt6::Test)
    if(AVIF_FOUND)
        target_compile_definitions(reader-tests PRIVATE HAVE_LIBAVIF)
    endif()
    add_test(NAME reader-tests COMMAND reader-tests -platform offscreen)
    add_executable(reader-bench tests/Benchmark.cpp)
    target_link_libraries(reader-bench PRIVATE reader)
endif()
