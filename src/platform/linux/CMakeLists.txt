target_sources(recon_fn PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/audio.c
    ${CMAKE_CURRENT_LIST_DIR}/crash_report_stub.c
    ${CMAKE_CURRENT_LIST_DIR}/files.c
    ${CMAKE_CURRENT_LIST_DIR}/log.c
    ${CMAKE_CURRENT_LIST_DIR}/shared_memory.c
    ${CMAKE_CURRENT_LIST_DIR}/sync.c
)
target_compile_definitions(recon_fn PRIVATE SEEDLESS_PLATFORM_LINUX=1 _GNU_SOURCE)
