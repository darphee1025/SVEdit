cmake_minimum_required(VERSION 3.22)

project(SVEdit
    VERSION 0.1.0
    DESCRIPTION "Verilog / SystemVerilog / UVM code editor for Linux, macOS and Windows"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

# 应用版本号：tag/CI 构建显式传入（例如 v261026.2）；本地构建回落到最近 tag。
set(SVEDIT_VERSION_OVERRIDE "" CACHE STRING "Explicit SVEdit version override (tag builds)")
if(SVEDIT_VERSION_OVERRIDE)
	set(SVEDIT_VERSION "${SVEDIT_VERSION_OVERRIDE}")
else()
	execute_process(
		COMMAND git describe --tags --abbrev=0
		WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
		OUTPUT_VARIABLE SVEDIT_GIT_DESCRIBE
		OUTPUT_STRIP_TRAILING_WHITESPACE
		ERROR_QUIET
		RESULT_VARIABLE SVEDIT_GIT_RESULT)
	if(SVEDIT_GIT_RESULT EQUAL 0 AND NOT SVEDIT_GIT_DESCRIBE STREQUAL "")
		set(SVEDIT_VERSION "${SVEDIT_GIT_DESCRIBE}")
	else()
		set(SVEDIT_VERSION "dev")
	endif()
endif()
string(REPLACE "\\" "\\\\" SVEDIT_VERSION "${SVEDIT_VERSION}")
string(REPLACE "\"" "\\\"" SVEDIT_VERSION "${SVEDIT_VERSION}")
message(STATUS "SVEdit: version ${SVEDIT_VERSION}")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

option(SVEDIT_BUILD_TESTS "Build SVEdit automated tests" ON)

# 双 Qt 支持：deepin 25 用 Qt6，CentOS 7.9 / Rocky 8 基线用 Qt5.15。
# SVEDIT_QT_MAJOR 只是优先项，实际使用哪个由环境决定，并在配置日志中打印。
set(SVEDIT_QT_MAJOR "6" CACHE STRING "优先使用的 Qt 主版本（6 或 5）")
set_property(CACHE SVEDIT_QT_MAJOR PROPERTY STRINGS 6 5)

find_package(QT NAMES Qt${SVEDIT_QT_MAJOR} Qt6 Qt5 REQUIRED COMPONENTS Core)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Gui Widgets)
if(SVEDIT_BUILD_TESTS)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Test)
endif()
message(STATUS "SVEdit: 使用 Qt${QT_VERSION_MAJOR}（优先项 ${SVEDIT_QT_MAJOR}）")

# ---------------------------------------------------------------------------
# 固定版本的上游源码（哈希见 docs/m0-环境盘点.md，本地改动见 third_party/PATCHES.md）
# ---------------------------------------------------------------------------
set(SCINTILLA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/scintilla")
set(LEXILLA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lexilla")

if(NOT EXISTS "${SCINTILLA_DIR}/version.txt" OR NOT EXISTS "${LEXILLA_DIR}/version.txt")
    message(FATAL_ERROR "third_party/scintilla 或 third_party/lexilla 缺失，请先解包固定版本源码")
endif()

file(READ "${SCINTILLA_DIR}/version.txt" SCINTILLA_VERSION_RAW)
file(READ "${LEXILLA_DIR}/version.txt" LEXILLA_VERSION_RAW)
string(REGEX REPLACE "[^0-9]" "" SCINTILLA_VERSION_NUM "${SCINTILLA_VERSION_RAW}")
string(REGEX REPLACE "[^0-9]" "" LEXILLA_VERSION_NUM "${LEXILLA_VERSION_RAW}")
message(STATUS "SVEdit: vendored Scintilla ${SCINTILLA_VERSION_NUM}, Lexilla ${LEXILLA_VERSION_NUM}")

# Scintilla 核心（源文件清单与 qt/ScintillaEditBase/ScintillaEditBase.pro 的 SOURCES 保持一致）
set(SCINTILLA_CORE_SOURCES
    src/XPM.cxx
    src/ViewStyle.cxx
    src/UniqueString.cxx
    src/UniConversion.cxx
    src/UndoHistory.cxx
    src/Style.cxx
    src/Selection.cxx
    src/ScintillaBase.cxx
    src/RunStyles.cxx
    src/RESearch.cxx
    src/PositionCache.cxx
    src/PerLine.cxx
    src/MarginView.cxx
    src/LineMarker.cxx
    src/KeyMap.cxx
    src/Indicator.cxx
    src/Geometry.cxx
    src/EditView.cxx
    src/Editor.cxx
    src/EditModel.cxx
    src/Document.cxx
    src/Decoration.cxx
    src/DBCS.cxx
    src/ContractionState.cxx
    src/CharClassify.cxx
    src/CharacterType.cxx
    src/CharacterCategoryMap.cxx
    src/ChangeHistory.cxx
    src/CellBuffer.cxx
    src/CaseFolder.cxx
    src/CaseConvert.cxx
    src/CallTip.cxx
    src/AutoComplete.cxx)

set(SCINTILLA_CORE_ABS "")
foreach(src ${SCINTILLA_CORE_SOURCES})
    if(NOT EXISTS "${SCINTILLA_DIR}/${src}")
        message(FATAL_ERROR "Scintilla 源文件缺失: ${src}（上游清单可能已变更）")
    endif()
    list(APPEND SCINTILLA_CORE_ABS "${SCINTILLA_DIR}/${src}")
endforeach()

find_package(Threads REQUIRED)
add_library(scintilla_core STATIC ${SCINTILLA_CORE_ABS})
# Scintilla 的 Editor.cxx 用到线程原语。glibc >= 2.34 已把 pthread 并入 libc，
# 但 CentOS 7 的 glibc 2.17 必须显式链接，否则静态库在最终链接阶段报
# "undefined reference to pthread_create / DSO missing from command line"。
target_link_libraries(scintilla_core PUBLIC Threads::Threads)
target_include_directories(scintilla_core PUBLIC
    "${SCINTILLA_DIR}/include"
    "${SCINTILLA_DIR}/src")
target_compile_definitions(scintilla_core PUBLIC SCINTILLA_QT=1)
set_target_properties(scintilla_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Scintilla 的 Qt 端口（含本地 TextCodecCompat 补丁）
set(SCINTILLA_QT_DIR "${SCINTILLA_DIR}/qt/ScintillaEditBase")
add_library(scintilla_qt STATIC
    "${SCINTILLA_QT_DIR}/PlatQt.cpp"
    "${SCINTILLA_QT_DIR}/ScintillaQt.cpp"
    "${SCINTILLA_QT_DIR}/ScintillaEditBase.cpp")
target_include_directories(scintilla_qt PUBLIC "${SCINTILLA_QT_DIR}")
target_link_libraries(scintilla_qt PUBLIC scintilla_core Qt${QT_VERSION_MAJOR}::Widgets)
set_target_properties(scintilla_qt PROPERTIES POSITION_INDEPENDENT_CODE ON AUTOMOC ON)
target_compile_definitions(scintilla_qt PRIVATE MAKING_LIBRARY=1)

# Lexilla 词法器集合（提供 SCE_V_* Verilog/SystemVerilog 词法）
file(GLOB LEXILLA_LEXLIB_SOURCES "${LEXILLA_DIR}/lexlib/*.cxx")
file(GLOB LEXILLA_LEXERS_SOURCES "${LEXILLA_DIR}/lexers/*.cxx")
add_library(lexilla STATIC
    ${LEXILLA_LEXLIB_SOURCES}
    ${LEXILLA_LEXERS_SOURCES}
    "${LEXILLA_DIR}/src/Lexilla.cxx")
target_include_directories(lexilla PUBLIC
    "${LEXILLA_DIR}/include"
    "${LEXILLA_DIR}/lexlib"
    "${LEXILLA_DIR}/src"
    "${SCINTILLA_DIR}/include")
set_target_properties(lexilla PROPERTIES POSITION_INDEPENDENT_CODE ON)

# QuickJS（模块图 ELK 布局引擎的宿主解释器；纯 C，与 Qt 版本无关）
# 源清单与上游 Makefile 的 QJS_LIB_OBJS 对齐（不含 quickjs-libc：嵌入引擎不提供 std/os）。
# 项目原本只启用 CXX；quickjs 是 .c 源码，需要显式启用 C 编译器（否则 .c 被静默跳过）。
enable_language(C)
set(QUICKJS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/quickjs")
foreach(src quickjs.c dtoa.c libregexp.c libunicode.c cutils.c)
    if(NOT EXISTS "${QUICKJS_DIR}/${src}")
        message(FATAL_ERROR "third_party/quickjs 源文件缺失: ${src}（见 third_party/quickjs/PATCHES.md）")
    endif()
endforeach()
add_library(quickjs STATIC
    "${QUICKJS_DIR}/quickjs.c"
    "${QUICKJS_DIR}/dtoa.c"
    "${QUICKJS_DIR}/libregexp.c"
    "${QUICKJS_DIR}/libunicode.c"
    "${QUICKJS_DIR}/cutils.c")
target_include_directories(quickjs PUBLIC "${QUICKJS_DIR}")
target_compile_definitions(quickjs PRIVATE _GNU_SOURCE CONFIG_VERSION="2025-04-26")
target_compile_options(quickjs PRIVATE -fwrapv)
set_target_properties(quickjs PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ---------------------------------------------------------------------------
# 应用
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SVEDIT_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
list(FILTER SVEDIT_SOURCES EXCLUDE REGEX "/main\\.cpp$")

if(WIN32)
    list(FILTER SVEDIT_SOURCES EXCLUDE REGEX "/terminal/")
    target_compile_definitions(scintilla_qt PUBLIC EXPORT_IMPORT_API=)
    add_compile_options(-Wa,-mbig-obj)
endif()
find_package(ZLIB REQUIRED)
add_library(svedit_core STATIC ${SVEDIT_SOURCES} third_party/mathjax/mathjax.qrc)
set_target_properties(svedit_core PROPERTIES AUTORCC ON)
add_subdirectory(standalone/diagrams)
add_subdirectory(standalone/svwave)
target_link_libraries(svedit_core PRIVATE ZLIB::ZLIB PUBLIC svdiagrams)
if(NOT WIN32)
    find_package(Iconv REQUIRED)
    target_link_libraries(svedit_core PRIVATE Iconv::Iconv)
endif()
target_include_directories(svedit_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(svedit_core PRIVATE svwave_ui)
target_link_libraries(svedit_core PUBLIC scintilla_qt lexilla quickjs Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Gui Qt${QT_VERSION_MAJOR}::Core)
set_target_properties(svedit_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(NOT WIN32)
# 内嵌终端用 forkpty：glibc ≥ 2.34 已并入 libc，CentOS 7 基线仍在 libutil。
include(CheckLibraryExists)
include(CheckSymbolExists)
if(APPLE)
    check_symbol_exists(forkpty "util.h" SVEDIT_FORKPTY_IN_LIBC)
else()
    check_symbol_exists(forkpty "pty.h" SVEDIT_FORKPTY_IN_LIBC)
endif()
if(NOT SVEDIT_FORKPTY_IN_LIBC)
    check_library_exists(util forkpty "" SVEDIT_FORKPTY_IN_UTIL)
    if(SVEDIT_FORKPTY_IN_UTIL)
        target_link_libraries(svedit_core PUBLIC util)
    endif()
endif()

# 完整终端后端：libghostty-vt（无界面 VT 内核，MIT）。静态库构建参数与
# 版本/哈希见 third_party/libghostty-vt/README.md；随仓库提供，缺失即配置失败。
if(APPLE)
    set(SVEDIT_GHOSTTY_VT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build-ghostty-macos")
else()
    set(SVEDIT_GHOSTTY_VT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libghostty-vt")
endif()
set(SVEDIT_GHOSTTY_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libghostty-vt/include")
if(EXISTS "${SVEDIT_GHOSTTY_VT_DIR}/lib/libghostty-vt.a"
    AND EXISTS "${SVEDIT_GHOSTTY_HEADERS}/ghostty/vt.h")
    add_library(ghostty_vt STATIC IMPORTED)
    set_target_properties(ghostty_vt PROPERTIES
        IMPORTED_LOCATION "${SVEDIT_GHOSTTY_VT_DIR}/lib/libghostty-vt.a"
        INTERFACE_INCLUDE_DIRECTORIES "${SVEDIT_GHOSTTY_HEADERS}")
    target_link_libraries(svedit_core PUBLIC ghostty_vt m)
    target_compile_definitions(svedit_core PUBLIC SVEDIT_HAVE_GHOSTTY_VT=1)
    # glibc < 2.34：shm_open/shm_unlink 在 librt（CentOS 7 基线）。
    check_library_exists(rt shm_open "" SVEDIT_SHM_IN_RT)
    if(SVEDIT_SHM_IN_RT)
        target_link_libraries(svedit_core PUBLIC rt)
    endif()
    message(STATUS "libghostty-vt: full terminal backend enabled")
else()
    message(FATAL_ERROR "${SVEDIT_GHOSTTY_VT_DIR} 缺失，请按 third_party/libghostty-vt/README.md 生成")
endif()

endif() # NOT WIN32

# 开发构建下允许从源码树 resources/ 读取随包资源；发布包按可执行文件相对路径查找。
target_compile_definitions(svedit_core PUBLIC
    SVEDIT_SOURCE_RESOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/resources"
    SVEDIT_GENERATED_RESOURCE_DIR="${CMAKE_BINARY_DIR}/resources"
    SVEDIT_SOURCE_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples"
    "SVEDIT_VERSION_STRING=\"${SVEDIT_VERSION}\"")

add_executable(svedit "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
svwave_deploy(svedit)
target_link_libraries(svedit PRIVATE svedit_core)
include(third_party/reader/Reader.cmake)
if(WIN32)
    target_sources(svedit PRIVATE packaging/windows/SVEdit.rc)
    target_include_directories(svedit PRIVATE packaging/windows)
    target_precompile_headers(svedit_core PRIVATE <QtWidgets>)
    set_target_properties(svedit PROPERTIES WIN32_EXECUTABLE TRUE OUTPUT_NAME SVEdit)
elseif(APPLE)
    set_target_properties(svedit PROPERTIES MACOSX_BUNDLE TRUE OUTPUT_NAME SVEdit
        MACOSX_BUNDLE_BUNDLE_NAME "SVEdit" MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}" MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.svedit.editor" MACOSX_BUNDLE_ICON_FILE "SVEdit.icns")
endif()

# 内置拼音的二进制索引在构建期生成：运行时只做哈希校验与反序列化，
# 不再对 40 万词条重复排序。TSV 仍是权威数据源，缓存缺失/损坏时引擎自动回退。
set(SVEDIT_PINYIN_DICTIONARY "${CMAKE_CURRENT_SOURCE_DIR}/resources/data/pinyin_full.tsv")
set(SVEDIT_PINYIN_INDEX "${CMAKE_BINARY_DIR}/resources/data/pinyin_full.index")
# 索引生成器只复用拼音算法，不链接包含全部窗口/编辑器/布局后端的 svedit_core。
# 显式列出 Q_OBJECT 头，避免自动 moc 把整个核心库拉进这个离线小工具。
add_executable(svedit_pinyin_index
	"${CMAKE_CURRENT_SOURCE_DIR}/tools/pinyin_index_tool.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/input/PinyinEngine.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/input/PinyinEngine.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/input/PinyinUserStore.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/input/PinyinUserStore.h")
target_include_directories(svedit_pinyin_index PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(svedit_pinyin_index PRIVATE Qt${QT_VERSION_MAJOR}::Core)
# 调试符号留在构建机没有收益；目标机只需要可执行文件与其 Qt5Core/标准运行库。
if(NOT APPLE)
add_custom_command(TARGET svedit_pinyin_index POST_BUILD
	COMMAND "${CMAKE_STRIP}" --strip-debug "$<TARGET_FILE:svedit_pinyin_index>"
	COMMENT "剥离拼音索引生成器调试信息"
	VERBATIM)
endif()
add_custom_command(
	OUTPUT "${SVEDIT_PINYIN_INDEX}"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/resources/data"
	COMMAND "$<TARGET_FILE:svedit_pinyin_index>" "${SVEDIT_PINYIN_DICTIONARY}" "${SVEDIT_PINYIN_INDEX}"
	DEPENDS svedit_pinyin_index "${SVEDIT_PINYIN_DICTIONARY}"
	COMMENT "生成内置拼音二进制索引"
	VERBATIM)
add_custom_target(svedit_pinyin_index_cache ALL DEPENDS "${SVEDIT_PINYIN_INDEX}")
add_dependencies(svedit svedit_pinyin_index_cache)

# F1 使用指南：docs/使用指南/*.md 是唯一内容源，构建时生成单文件离线 HTML。
# 生成器只用 CMake，Qt5/CentOS 7 基线容器不需要 Python 或 Node。
# 这是 Always 目标：文件删除不会让其余依赖变新，只有每次构建重新 glob 才能可靠移除旧主题。
set(SVEDIT_USAGE_GUIDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/docs/使用指南")
set(SVEDIT_USAGE_GUIDE_HTML "${CMAKE_BINARY_DIR}/resources/usage-guide.html")
add_custom_target(svedit_usage_guide ALL
    COMMAND "${CMAKE_COMMAND}"
        "-DSVEDIT_GUIDE_SOURCE_DIR=${SVEDIT_USAGE_GUIDE_DIR}"
        "-DSVEDIT_GUIDE_OUTPUT=${SVEDIT_USAGE_GUIDE_HTML}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_usage_guide.cmake"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_usage_guide.cmake"
    COMMENT "从 Markdown 生成 F1 使用指南"
    VERBATIM)
add_dependencies(svedit svedit_usage_guide)

# ---------------------------------------------------------------------------
# 测试
# ---------------------------------------------------------------------------
if(SVEDIT_BUILD_TESTS)
    enable_testing()
    file(GLOB SVEDIT_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_*.cpp")
    foreach(test_src ${SVEDIT_TEST_SOURCES})
        get_filename_component(test_name ${test_src} NAME_WE)
        add_executable(${test_name} ${test_src})
        target_link_libraries(${test_name} PRIVATE svedit_core Qt${QT_VERSION_MAJOR}::Test)
        add_dependencies(${test_name} svedit_pinyin_index_cache svedit_usage_guide)
        set_target_properties(${test_name} PROPERTIES AUTOMOC ON)
        add_test(NAME ${test_name} COMMAND ${test_name})
        # TIMEOUT 让挂起的用例（典型是 pty/fork 在负载下的偶发死锁）按失败收场而不是
        # 拖住整条流水线；配合 ctest --repeat after-timeout:<n> 重跑一次。
        set_tests_properties(${test_name} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SVEDIT_TESTS=1"
            TIMEOUT 240)
        if(test_name STREQUAL "tst_terminal")
            # 终端用例起交互 shell（forkpty），并行跑时偶发在进程退出阶段挂住：
            # 用例全部 PASS、打印 Finished testing 后 240s 不返回（v261208.1、v261209.2
            # 两次流水线 Timeout，本地 -j4 连跑 3 次全绿）。单独排队跑，降低 fork 前的负载。
            set_tests_properties(${test_name} PROPERTIES RUN_SERIAL TRUE)
        endif()
    endforeach()
    svwave_deploy(tst_media_preview)
endif()

message(STATUS "SVEdit configure done: Qt ${QT_VERSION} (major ${QT_VERSION_MAJOR}), build type ${CMAKE_BUILD_TYPE}")
