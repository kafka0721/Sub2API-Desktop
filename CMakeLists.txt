cmake_minimum_required(VERSION 3.20)

project(Sub2APIDesktop VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Allow CMake to auto-discover local Qt 6.11.2 MinGW installation if CMAKE_PREFIX_PATH is unset
if(NOT DEFINED CMAKE_PREFIX_PATH AND EXISTS "D:/Qt/6.11.2/mingw_64")
    list(APPEND CMAKE_PREFIX_PATH "D:/Qt/6.11.2/mingw_64")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Sql Charts Test)

if(MINGW OR CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8 -Wall -Wextra)
elseif(MSVC)
    add_compile_options(/utf-8 /W3)
endif()

set(CORE_SOURCES
    src/core/Models.h
    src/core/SecureCrypto.h
    src/core/SecureCrypto.cpp
    src/core/SingleInstanceGuard.h
    src/core/SingleInstanceGuard.cpp
    src/core/TokenBucket.h
    src/core/TokenBucket.cpp
    src/core/TokenEstimator.h
    src/core/TokenEstimator.cpp
    src/db/DatabaseManager.h
    src/db/DatabaseManager.cpp
    src/gateway/HttpParser.h
    src/gateway/HttpParser.cpp
    src/gateway/MockBackend.h
    src/gateway/MockBackend.cpp
    src/gateway/GatewayServer.h
    src/gateway/GatewayServer.cpp
    src/gateway/LoadTester.h
    src/gateway/LoadTester.cpp
)

add_library(sub2api_core STATIC ${CORE_SOURCES})
target_include_directories(sub2api_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(sub2api_core PUBLIC
    Qt6::Core
    Qt6::Network
    Qt6::Sql
)

set(UI_WIDGET_SOURCES
    src/ui/ThemeManager.h
    src/ui/ThemeManager.cpp
    src/ui/PassphraseDialog.h
    src/ui/PassphraseDialog.cpp
    src/ui/RequestDetailDialog.h
    src/ui/RequestDetailDialog.cpp
    src/ui/MonitorPage.h
    src/ui/MonitorPage.cpp
    src/ui/ChannelPage.h
    src/ui/ChannelPage.cpp
    src/ui/PolicyPage.h
    src/ui/PolicyPage.cpp
    src/ui/ReportPage.h
    src/ui/ReportPage.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
)

add_library(sub2api_ui STATIC ${UI_WIDGET_SOURCES})
target_link_libraries(sub2api_ui PUBLIC
    sub2api_core
    Qt6::Widgets
    Qt6::Charts
)

qt_add_executable(Sub2APIDesktop WIN32 src/main.cpp)
target_link_libraries(Sub2APIDesktop PRIVATE sub2api_ui)

# Copy SQL scripts beside the executable for self-contained distribution
add_custom_command(TARGET Sub2APIDesktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/sql"
        "$<TARGET_FILE_DIR:Sub2APIDesktop>/sql"
)

enable_testing()
qt_add_executable(Sub2APITests tests/UnitTests.cpp)
target_link_libraries(Sub2APITests PRIVATE
    sub2api_core
    Qt6::Test
)
add_test(NAME Sub2APITests COMMAND Sub2APITests -o -,txt)

qt_add_executable(Sub2APIGuiSmokeTest tests/GuiSmokeTest.cpp)
target_link_libraries(Sub2APIGuiSmokeTest PRIVATE
    sub2api_ui
    Qt6::Test
)
add_test(NAME Sub2APIGuiSmokeTest COMMAND Sub2APIGuiSmokeTest -o -,txt)
set_tests_properties(Sub2APIGuiSmokeTest PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
