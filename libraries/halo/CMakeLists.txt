# ---------------------------------------------------------------------------
# libraries/halo  -  RestHalo (shared library)
# ---------------------------------------------------------------------------

file(GLOB_RECURSE HALO_SOURCES src/*.cxx)
file(GLOB_RECURSE HALO_HEADERS inc/*.h)

add_library(${HALO_LIB} SHARED ${HALO_SOURCES})

target_include_directories(
  ${HALO_LIB} PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/inc>
                     $<INSTALL_INTERFACE:include>)

target_link_libraries(${HALO_LIB} PUBLIC RestCore RestTools RestAnalysis
                                         ${ROOT_TARGET_LIBRARIES})

rest_attach_dictionary(
  ${HALO_LIB}
  HEADERS
  ${HALO_HEADERS}
  INCLUDE_DIRS
  ${CMAKE_CURRENT_SOURCE_DIR}/inc
  ${CMAKE_SOURCE_DIR}/source/core/inc
  ${CMAKE_SOURCE_DIR}/source/tools/inc
  ${CMAKE_SOURCE_DIR}/source/analysis/inc)

install(
  TARGETS ${HALO_LIB}
  LIBRARY DESTINATION lib
  ARCHIVE DESTINATION lib/static)
install(
  FILES ${CMAKE_CURRENT_BINARY_DIR}/lib${HALO_LIB}_rdict.pcm
        ${CMAKE_CURRENT_BINARY_DIR}/lib${HALO_LIB}.rootmap
  DESTINATION lib
  OPTIONAL)
install(FILES ${HALO_HEADERS} DESTINATION include)
