# ---------------------------------------------------------------------------
# packages/restG4 - optional Geant4 application package
# ---------------------------------------------------------------------------

# When this package is built on its own (not from rest-framework)
if(CMAKE_PROJECT_NAME STREQUAL "restG4")
  cmake_minimum_required(VERSION 3.18)
  project(restG4 LANGUAGES CXX)

  set(ROOT_REQUIRED_LIBRARIES
      Core
      RIO
      Tree
      Graf
      Hist
      Physics
      Geom)
  find_package(ROOT 6.24 REQUIRED COMPONENTS ${ROOT_REQUIRED_LIBRARIES})
  include(${ROOT_USE_FILE})

  set(ROOT_TARGET_LIBRARIES "")
  foreach(_root_lib IN LISTS ROOT_REQUIRED_LIBRARIES)
    list(APPEND ROOT_TARGET_LIBRARIES ROOT::${_root_lib})
  endforeach()

  find_package(yaml-cpp REQUIRED)
  if(TARGET yaml-cpp::yaml-cpp)
    set(YAML_CPP_TARGET yaml-cpp::yaml-cpp)
  else()
    set(YAML_CPP_TARGET yaml-cpp)
  endif()

  # On its own: the names that rest-framework defines
  set(GEANT4_LIB RestGeant4)
else()
  set(YAML_CPP_TARGET yaml-cpp::yaml-cpp)
endif()

# Required: Geant4
find_package(Geant4 REQUIRED ui_all vis_all)
include(${Geant4_USE_FILE})

if(Geant4_VERSION VERSION_LESS 11.0.0)
  add_compile_definitions(GEANT4_VERSION_LESS_11_0_0)
endif()

if(NOT EXISTS "${Geant4_INCLUDE_DIRS}/G4RunManagerFactory.hh")
  add_compile_definitions(GEANT4_WITHOUT_G4RunManagerFactory)
endif()

# Sources of the application
file(GLOB_RECURSE RESTG4_SOURCES src/*.cxx)

add_library(RestG4 SHARED ${RESTG4_SOURCES})

target_include_directories(
  RestG4 SYSTEM
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
         $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/libraries/geant4/inc>
         $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/source/core/inc>
         $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/source/tools/inc>)

# Dependencies of the application (YAML_CPP_TARGET: yaml-cpp before 0.8 has no
# yaml-cpp::yaml-cpp when built on its own)
target_link_libraries(
  RestG4 PUBLIC RestCore RestTools ${GEANT4_LIB} ${Geant4_LIBRARIES}
                ${ROOT_TARGET_LIBRARIES} ${YAML_CPP_TARGET})

file(COPY ${CMAKE_CURRENT_SOURCE_DIR}/examples
     DESTINATION ${CMAKE_CURRENT_BINARY_DIR})

install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/examples/
        DESTINATION examples/restG4)
# The headers of the application are not installed: their generic names
# (Application.h, RunAction.h...) would collide with those of other Geant4
# applications, and nothing outside this package builds against RestG4
install(TARGETS RestG4 DESTINATION lib)

# --- The executable ---
add_executable(restG4 main.cxx)
target_link_libraries(restG4 PRIVATE RestG4)
if(COMMAND rest_link_registered_libraries)
  rest_link_registered_libraries(restG4 ${GEANT4_LIB})
endif()
install(TARGETS restG4 RUNTIME DESTINATION bin)

# --- CRY: the cosmic-ray showers of the cry generator, only if CRY is found ---
option(REST_CRY "restG4 with CRY, for the cry generator (requires CRY)" ON)
if(REST_CRY)
  # cmake/FindCRY.cmake of REST: CRY_PATH, or $CRYHOME of the CRY setup script
  # (source <cry>/setup)
  list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake")
  find_package(CRY QUIET)
  if(NOT CRY_FOUND)
    message(WARNING "CRY not found, restG4 without the cry generator "
                    "(source the CRY setup, set -DCRY_PATH or -DREST_CRY=OFF)")
    set(REST_CRY OFF)
  endif()
endif()
if(REST_CRY)
  # In the executable: CRY builds only a static library, maybe without -fPIC,
  # which cannot go in the shared library RestG4. The data tables of the build,
  # $CRYDATAPATH at run time if set
  target_sources(restG4 PRIVATE cry/CRYEngine.cxx)
  target_compile_definitions(restG4 PRIVATE REST_CRY
                                            CRY_DATA_PATH="${CRY_DATA_DIR}")
  target_link_libraries(restG4 PRIVATE CRY::CRY)
  set_target_properties(restG4 PROPERTIES POSITION_INDEPENDENT_CODE OFF)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(restG4 PRIVATE -no-pie)
  endif()
endif()
message(STATUS "restG4 with CRY: ${REST_CRY}")

# --- restG4Optics: optical response tables (optics/) ---
file(GLOB RESTG4OPTICS_SOURCES optics/*.cxx)
add_executable(restG4Optics ${RESTG4OPTICS_SOURCES})
target_include_directories(restG4Optics
                           PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/optics)
target_link_libraries(
  restG4Optics PRIVATE RestCore RestTools ${GEANT4_LIB} ${Geant4_LIBRARIES}
                       ${ROOT_TARGET_LIBRARIES} ${YAML_CPP_TARGET})
install(TARGETS restG4Optics RUNTIME DESTINATION bin)

# The examples as tests (BUILD_TESTING): restG4 and restManager run on a copy of
# examples/
if(BUILD_TESTING)
  add_subdirectory(test)
endif()
