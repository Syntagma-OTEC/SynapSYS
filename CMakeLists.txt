cmake_minimum_required(VERSION 3.16)
project(SynapSYS_Client LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

add_compile_options(-O2 -Wall -Wextra -Wpedantic -fstack-protector-strong -D_FORTIFY_SOURCE=2)
add_link_options(-Wl,-z,relro,-z,now)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Widgets Svg Concurrent)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

file(GLOB_RECURSE FORMS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.ui"
)

file(GLOB_RECURSE RESOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.qrc"
)

set(TRANSLATIONS
        lang/client_en_US.ts
)

set(QM_FILES "")
foreach(TS_FILE ${TRANSLATIONS})
    get_filename_component(TS_NAME ${TS_FILE} NAME_WE)
    set(QM_FILE "${CMAKE_CURRENT_BINARY_DIR}/${TS_NAME}.qm")
    list(APPEND QM_FILES ${QM_FILE})

    add_custom_command(
            OUTPUT ${QM_FILE}
            COMMAND lrelease ${CMAKE_SOURCE_DIR}/${TS_FILE} -qm ${QM_FILE}
            DEPENDS ${CMAKE_SOURCE_DIR}/${TS_FILE}
            COMMENT "Compiling translation ${TS_FILE}"
    )
endforeach()

add_custom_target(Translations ALL DEPENDS ${QM_FILES})

set(CMAKE_AUTOUIC_SEARCH_PATHS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/components
)

qt_add_executable(SynapSYS_Client
        ${SOURCES}
        ${HEADERS}
        ${FORMS}
        ${RESOURCES}
)

add_dependencies(SynapSYS_Client Translations)

foreach(QM_FILE ${QM_FILES})
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy ${QM_FILE} $<TARGET_FILE_DIR:SynapSYS_Client>
            COMMENT "Copying ${QM_FILE} to output directory"
    )
endforeach()

target_include_directories(SynapSYS_Client PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/components
        ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(SynapSYS_Client PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::Widgets
        Qt6::Svg
        Qt6::Concurrent
        sodium
)

# Copy assets
if(WIN32)
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND xcopy /E /I /Y "${CMAKE_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:SynapSYS_Client>/assets" > nul
            COMMENT "Copying assets (Windows)"
    )
else()
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets
            $<TARGET_FILE_DIR:SynapSYS_Client>/assets
            COMMENT "Copying assets"
    )
endif()