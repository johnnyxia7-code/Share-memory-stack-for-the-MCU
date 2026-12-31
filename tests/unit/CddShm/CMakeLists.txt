autosar_add_unit_test(NAME test_shmchannel SOURCES test_shmchannel.c MODULES CddShm Det
                      INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})
autosar_add_unit_test(NAME test_cddshm SOURCES test_cddshm.c MODULES Det CddShm)

# Two threads hammering one channel: validates the lock-free hand-over.
find_package(Threads)
if(Threads_FOUND)
  autosar_add_unit_test(NAME test_shmchannel_threads SOURCES test_shmchannel_threads.c MODULES CddShm Det)
  target_link_libraries(test_shmchannel_threads PRIVATE Threads::Threads)
endif()
