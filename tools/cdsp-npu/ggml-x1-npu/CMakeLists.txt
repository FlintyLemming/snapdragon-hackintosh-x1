ggml_add_backend_library(ggml-x1-npu
                         ggml-x1-npu.cpp)
target_link_libraries(ggml-x1-npu PRIVATE ${CMAKE_DL_LIBS})
