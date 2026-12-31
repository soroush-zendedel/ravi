# llama-cli-impl: CLI logic, reusable by app

set(TARGET llama-cli-impl)

add_library(${TARGET} cli.cpp
                      session-result.cpp
                      session-result.h
                      ravi-tui.cpp
                      ravi-tui.h
                      cli-client.cpp
                      cli-context.cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(LLAMA_AFSUN "Enable native Afsun text output" ON)
    if(LLAMA_AFSUN)
        target_sources(${TARGET} PRIVATE afsun-chat.cpp)
        add_subdirectory(${PROJECT_SOURCE_DIR}/plugins/output/afsun ${CMAKE_CURRENT_BINARY_DIR}/afsun)
        target_link_libraries(${TARGET} PUBLIC ravi-afsun-output)
        target_compile_definitions(${TARGET} PRIVATE LLAMA_AFSUN)
    endif()
endif()
set_target_properties(${TARGET} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

target_include_directories(${TARGET} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ../server)
target_link_libraries(${TARGET} PUBLIC llama-server-impl llama-common ${CMAKE_THREAD_LIBS_INIT})

if(LLAMA_TOOLS_INSTALL)
    install(TARGETS ${TARGET} LIBRARY)
endif()

# Native CLI and compatibility executable

foreach(target ravi llama-cli)
    add_executable(${target} main.cpp)
    target_link_libraries(${target} PRIVATE llama-cli-impl)
    target_compile_features(${target} PRIVATE cxx_std_17)
endforeach()

if(LLAMA_TOOLS_INSTALL)
    install(TARGETS ravi llama-cli RUNTIME)
endif()

if(LLAMA_BUILD_TESTS AND LLAMA_AFSUN AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(test-afsun ../../tests/test-afsun.cpp)
    target_link_libraries(test-afsun PRIVATE llama-cli-impl)
    target_compile_features(test-afsun PRIVATE cxx_std_17)
    add_test(NAME test-afsun COMMAND test-afsun)
    set_tests_properties(test-afsun PROPERTIES LABELS "quick;standard;full")
endif()
