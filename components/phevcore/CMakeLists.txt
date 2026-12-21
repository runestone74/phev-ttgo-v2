# Wraps the phev-remote/phevcore git submodule (third_party/phevcore) as an ESP-IDF component.
set(PHEVCORE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../third_party/phevcore")
if(CONFIG_PHEV_WITH_PHEVCORE AND EXISTS "${PHEVCORE_DIR}/src")
    file(GLOB PHEVCORE_SRCS "${PHEVCORE_DIR}/src/msg/*.c" "${PHEVCORE_DIR}/src/phev/*.c")
    idf_component_register(SRCS ${PHEVCORE_SRCS}
                           INCLUDE_DIRS "${PHEVCORE_DIR}/include"
                           REQUIRES json lwip)
    # Upstream code targets several platforms; keep its warnings out of our -Werror build.
    target_compile_options(${COMPONENT_LIB} PRIVATE -w -DTCP_READ_TIMEOUT=1000)
else()
    idf_component_register()
endif()
