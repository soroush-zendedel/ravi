# dependencies

find_package(Threads REQUIRED)

# third-party

# ...

# flags

llama_add_compile_flags()

# tools

add_subdirectory(batched-bench)
add_subdirectory(llama-bench)
add_subdirectory(completion)
add_subdirectory(perplexity)
if (LLAMA_BUILD_SERVER)
    add_subdirectory(${PROJECT_SOURCE_DIR}/src/cli ${CMAKE_CURRENT_BINARY_DIR}/ravi-cli)
    add_subdirectory(${PROJECT_SOURCE_DIR}/src/server ${CMAKE_CURRENT_BINARY_DIR}/ravi-server)
endif()
add_subdirectory(tokenize)
add_subdirectory(tts)
add_subdirectory(${PROJECT_SOURCE_DIR}/src/multimodal ${CMAKE_CURRENT_BINARY_DIR}/multimodal)
add_subdirectory(fit-params)
add_subdirectory(results)
