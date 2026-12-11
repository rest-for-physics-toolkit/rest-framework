cmake_minimum_required(VERSION 3.18)
project(
  REST
  VERSION 3.1.0
  LANGUAGES CXX)

# ---------------------------------------------------------------------------
# ccache: compiled objects cached, fast rebuilds after reconfiguring or
# switching branches. Used if found, unless REST_USE_CCACHE is OFF or a compiler
# launcher is already given (-DCMAKE_CXX_COMPILER_LAUNCHER=...)
# ---------------------------------------------------------------------------
option(REST_USE_CCACHE "Use ccache as compiler launcher if found" ON)
if(REST_USE_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
  find_program(CCACHE_PROGRAM ccache)
  if(CCACHE_PROGRAM)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    message(STATUS "Using ccache: ${CCACHE_PROGRAM}")
  endif()
endif()

# ---------------------------------------------------------------------------
# Canonical REST target names
# ---------------------------------------------------------------------------
set(RAW_LIB RestRaw)
set(GEANT4_LIB RestGeant4)
set(DETECTOR_LIB RestDetector)
set(TRACK_LIB RestTrack)
set(CONNECTORS_LIB RestConnectors)
set(HALO_LIB RestHalo)

# ---------------------------------------------------------------------------
# ROOT and C++ standard
# ---------------------------------------------------------------------------
set(ROOT_REQUIRED_LIBRARIES
    Core
    RIO
    Tree
    Graf
    Hist
    Minuit2
    Physics
    Matrix
    Geom
    Gui
    Eve
    RGL
    TreePlayer
    ROOTDataFrame
    RooFitCore
    RooFit
    TMVA)

find_package(ROOT 6.26 REQUIRED COMPONENTS ${ROOT_REQUIRED_LIBRARIES})
include(${ROOT_USE_FILE})

set(ROOT_TARGET_LIBRARIES "")
foreach(_root_lib IN LISTS ROOT_REQUIRED_LIBRARIES)
  list(APPEND ROOT_TARGET_LIBRARIES ROOT::${_root_lib})
endforeach()

# C++17 by default (override with -DCMAKE_CXX_STANDARD=20). If ROOT was built
# with a newer standard, the ROOT:: targets raise it through their compile
# features.
set(CMAKE_CXX_STANDARD
    17
    CACHE STRING "C++ standard")
if(CMAKE_CXX_STANDARD LESS 17)
  message(FATAL_ERROR "REST requires C++17 or later.")
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Compiler flags
# ---------------------------------------------------------------------------
add_compile_options(-fPIC -Wall -Wextra -Wno-unused-parameter)
# No fused multiply-adds (a * b + c rounded once): clang contracts by default on
# arm64 (macOS), gcc only with FMA instructions; without them the results are
# the same on every platform
add_compile_options(-ffp-contract=off)
# Warnings of clang (macOS) that gcc does not give with -Wall: unused constants
# of the file (clang also warns about variables only incremented, gcc cannot)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options(-Wunused-const-variable=1)
endif()
# On by default: a warning is seen (as an error) where it is introduced, not in
# the validation. Off for a compiler newer than the validated ones, if it adds
# warnings
option(REST_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
if(REST_WARNINGS_AS_ERRORS)
  add_compile_options(-Werror -Wno-cast-function-type -Wno-unknown-pragmas)
endif()

# ---------------------------------------------------------------------------
# Install prefix guard - never pollute /usr/local
# ---------------------------------------------------------------------------
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT OR CMAKE_INSTALL_PREFIX STREQUAL
                                                  "/usr/local")
  if(DEFINED ENV{REST_PATH})
    set(CMAKE_INSTALL_PREFIX
        "$ENV{REST_PATH}"
        CACHE PATH "" FORCE)
  else()
    set(CMAKE_INSTALL_PREFIX
        "${CMAKE_SOURCE_DIR}/install"
        CACHE PATH "" FORCE)
  endif()
  message(STATUS "Install prefix set to: ${CMAKE_INSTALL_PREFIX}")
endif()

# macOS: the installed executables and macros find the REST libraries in
# <prefix>/lib without DYLD_LIBRARY_PATH (SIP removes it in the processes
# launched by the system shells, e.g. /bin/sh scripts)
if(APPLE)
  set(CMAKE_INSTALL_RPATH "@loader_path/../lib")
endif()

# ---------------------------------------------------------------------------
# External dependencies
# ---------------------------------------------------------------------------
find_package(yaml-cpp REQUIRED)
# yaml-cpp < 0.8 only exports the target 'yaml-cpp' (or just YAML_CPP_*
# variables)
if(NOT TARGET yaml-cpp::yaml-cpp)
  if(TARGET yaml-cpp)
    add_library(yaml-cpp::yaml-cpp ALIAS yaml-cpp)
  else()
    add_library(yaml-cpp::yaml-cpp INTERFACE IMPORTED)
    set_target_properties(
      yaml-cpp::yaml-cpp
      PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${YAML_CPP_INCLUDE_DIR}"
                 INTERFACE_LINK_LIBRARIES "${YAML_CPP_LIBRARIES}")
  endif()
endif()

# ---------------------------------------------------------------------------
# rest_link_registered_libraries(<target> <lib>...) REST classes register
# themselves from static initializers, so a library may be needed even if the
# target uses none of its symbols. Linkers using --as-needed (default on Ubuntu
# and others, or set in LDFLAGS) would drop it, so the target is linked with
# --no-as-needed; on macOS each one is a needed library (-needed_library), kept
# also with -dead_strip_dylibs (set in LDFLAGS, e.g. by conda-forge). Libraries
# whose target does not exist (disabled) are skipped. The build-tree path of the
# libraries is written as RPATH, not RUNPATH: it is searched before
# LD_LIBRARY_PATH, so the executables and tests of the build load its libraries,
# not others with the same name in LD_LIBRARY_PATH (e.g. a legacy REST
# installation). The installed ones use thisREST.sh.
# ---------------------------------------------------------------------------
function(rest_link_registered_libraries target)
  set(_libs "")
  foreach(_lib ${ARGN})
    if(TARGET ${_lib})
      list(APPEND _libs ${_lib})
    endif()
  endforeach()
  target_link_libraries(${target} PRIVATE ${_libs})
  if(APPLE)
    foreach(_lib ${_libs})
      get_target_property(_type ${_lib} TYPE)
      if(_type STREQUAL "SHARED_LIBRARY")
        target_link_options(${target} PRIVATE
                            "LINKER:-needed_library,$<TARGET_FILE:${_lib}>")
      endif()
    endforeach()
  elseif(NOT WIN32)
    target_link_options(${target} PRIVATE "LINKER:--no-as-needed"
                        "LINKER:--disable-new-dtags")
  endif()
endfunction()

# ---------------------------------------------------------------------------
# ROOT dictionary output directory (shared by all sub-projects)
# ---------------------------------------------------------------------------
set(ROOT_DICT_OUTPUT_DIR "${CMAKE_BINARY_DIR}/rootdict")
file(MAKE_DIRECTORY ${ROOT_DICT_OUTPUT_DIR})

# ---------------------------------------------------------------------------
# Automatic dictionary generation helper (no LinkDef/XML required)
# ---------------------------------------------------------------------------
function(rest_attach_dictionary target)
  set(options)
  set(oneValueArgs)
  set(multiValueArgs HEADERS INCLUDE_DIRS)
  cmake_parse_arguments(RAD "${options}" "${oneValueArgs}" "${multiValueArgs}"
                        ${ARGN})

  if(NOT RAD_HEADERS)
    return()
  endif()

  if(NOT COMMAND ROOT_GENERATE_DICTIONARY)
    message(FATAL_ERROR "ROOT_GENERATE_DICTIONARY is not available.")
  endif()

  set(_dict_options "")
  foreach(_inc IN LISTS RAD_INCLUDE_DIRS)
    list(APPEND _dict_options -I${_inc})
  endforeach()

  # LinkDef with the class or namespace named as each header (what rootcling
  # selects without LinkDef): without it rootcling scans every declaration of
  # the headers (also std and ROOT templates) and crashes (segmentation
  # violation in RScanner::TraverseTemplateInstantiations) once the headers grow
  # (ROOT 6.36) Written at build time (cmake/scripts/RestGenerateLinkDef.cmake),
  # again when a header changes; the name must end in LinkDef.h for rootcling to
  # read it as one
  set(_rest_linkdef ${CMAKE_CURRENT_BINARY_DIR}/${target}_LinkDef.h)
  string(REPLACE ";" "|" _linkdef_headers "${RAD_HEADERS}")
  add_custom_command(
    OUTPUT ${_rest_linkdef}
    COMMAND
      ${CMAKE_COMMAND} -DOUTPUT=${_rest_linkdef} "-DHEADERS=${_linkdef_headers}"
      -P ${CMAKE_SOURCE_DIR}/cmake/scripts/RestGenerateLinkDef.cmake
    DEPENDS ${RAD_HEADERS}
            ${CMAKE_SOURCE_DIR}/cmake/scripts/RestGenerateLinkDef.cmake
    COMMENT "Generating ${target}_LinkDef.h"
    VERBATIM)

  # The headers by name ("as included", found in the include directories of the
  # target): rootcling stores them in the dictionary and ROOT loads them when a
  # class is autoloaded, from ROOT_INCLUDE_PATH (the installed include/). With
  # the absolute path of the source tree, an install without the sources (the
  # Docker image) fails ("Missing FileEntry for ...h")
  set(_dict_headers "")
  foreach(_header IN LISTS RAD_HEADERS)
    get_filename_component(_name ${_header} NAME)
    list(APPEND _dict_headers ${_name})
  endforeach()

  root_generate_dictionary(
    G__${target}
    ${_dict_headers}
    MODULE
    ${target}
    LINKDEF
    ${_rest_linkdef}
    OPTIONS
    ${_dict_options})
endfunction()

# ---------------------------------------------------------------------------
# Subdirectories activation via unifed flags
# ---------------------------------------------------------------------------
add_subdirectory(source/tools)
add_subdirectory(source/core)
add_subdirectory(source/analysis)

option(${GEANT4_LIB} "Build the geant4 library" ON)
if(${GEANT4_LIB})
  add_subdirectory(libraries/geant4)
endif()

option(${RAW_LIB} "Build the raw-signal library" ON)
if(${RAW_LIB})
  add_subdirectory(libraries/raw)
endif()

option(${DETECTOR_LIB} "Build the detector library" ON)
if(${DETECTOR_LIB})
  add_subdirectory(libraries/detector)
endif()

option(${TRACK_LIB} "Build the track library" ON)
if(${TRACK_LIB})
  add_subdirectory(libraries/track)
endif()

option(${HALO_LIB} "Build the haloscope library" ON)
if(${HALO_LIB})
  add_subdirectory(libraries/halo)
endif()

# After the libraries it connects, so that their targets exist
option(${CONNECTORS_LIB} "Build the connectors library" ON)
if(${CONNECTORS_LIB})
  add_subdirectory(libraries/connectors)
endif()

# Libraries with registered events/processes, linked by executables and macros
set(REST_LIBRARIES
    RestTools
    RestCore
    RestAnalysis
    ${RAW_LIB}
    ${DETECTOR_LIB}
    ${TRACK_LIB}
    ${GEANT4_LIB}
    ${CONNECTORS_LIB}
    ${HALO_LIB})

# Tests (GoogleTest, ctest): OFF by default. Unit tests in the test/ directory
# of each component (cmake/RestTests.cmake), label = component (ctest -L core);
# the pipelines of the examples on real data (label pipelines, examples/test);
# the restG4 examples are tests only with REST_G4 (label restG4). ctest runs all
# of them; the target check builds and runs them
option(BUILD_TESTING "Build the tests (requires GoogleTest)" OFF)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  enable_testing()
  add_custom_target(rest_tests)
  add_custom_target(
    check
    COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    DEPENDS rest_tests
    USES_TERMINAL)
  include(${CMAKE_SOURCE_DIR}/cmake/RestTests.cmake)
  foreach(_component IN ITEMS source/tools source/core source/analysis)
    if(EXISTS ${CMAKE_SOURCE_DIR}/${_component}/test/CMakeLists.txt)
      add_subdirectory(${_component}/test)
    endif()
  endforeach()
  # The libraries enabled (their targets exist)
  foreach(_library IN ITEMS raw detector track geant4 connectors halo)
    string(SUBSTRING ${_library} 0 1 _first)
    string(TOUPPER ${_first} _first)
    string(SUBSTRING ${_library} 1 -1 _rest)
    if(TARGET Rest${_first}${_rest}
       AND EXISTS ${CMAKE_SOURCE_DIR}/libraries/${_library}/test/CMakeLists.txt)
      add_subdirectory(libraries/${_library}/test)
    endif()
  endforeach()
  # Pipeline tests of the examples (label pipelines): real data of
  # rest-common-data through the raw, detector, track and connectors libraries
  if(TARGET ${RAW_LIB}
     AND TARGET ${DETECTOR_LIB}
     AND TARGET ${TRACK_LIB}
     AND TARGET ${CONNECTORS_LIB})
    add_subdirectory(examples/test)
  endif()
endif()

option(REST_G4
       "Build the optional restG4 package application (requires Geant4)" ON)
if(REST_G4)
  find_package(Geant4 QUIET)
  if(NOT Geant4_FOUND)
    message(STATUS "restG4: Geant4 not found, not built (set Geant4_DIR)")
    set(REST_G4 OFF)
  endif()
endif()
if(REST_G4)
  add_subdirectory(packages/restG4)
endif()

option(
  REST_GARFIELD
  "Build the optional restGarfield package application (requires Garfield++)"
  ON)
if(REST_GARFIELD)
  find_package(Garfield QUIET HINTS $ENV{GARFIELD_INSTALL} $ENV{GARFIELD_HOME})
  if(NOT Garfield_FOUND OR NOT TARGET ${DETECTOR_LIB})
    message(
      STATUS
        "restGarfield: Garfield++ or ${DETECTOR_LIB} not found, not built (set GARFIELD_INSTALL)"
    )
    set(REST_GARFIELD OFF)
  endif()
endif()
if(REST_GARFIELD)
  add_subdirectory(packages/restGarfield)
endif()

option(REST_DAQ
       "Build the optional restDAQ package application (requires readline)" OFF)
if(REST_DAQ AND NOT TARGET ${RAW_LIB})
  message(STATUS "restDAQ: ${RAW_LIB} not built, restDAQ not built")
  set(REST_DAQ OFF)
endif()
if(REST_DAQ)
  add_subdirectory(packages/restDAQ)
endif()

# Documentation (Doxygen, optional): target `doc`, HTML in <build>/doc/html
find_package(Doxygen QUIET OPTIONAL_COMPONENTS dot)
if(DOXYGEN_FOUND)
  if(DOXYGEN_DOT_FOUND)
    set(REST_DOXYGEN_HAVE_DOT YES)
  else()
    set(REST_DOXYGEN_HAVE_DOT NO)
  endif()
  configure_file(${CMAKE_SOURCE_DIR}/doc/Doxyfile.in
                 ${CMAKE_BINARY_DIR}/Doxyfile @ONLY)
  add_custom_target(
    doc
    COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_BINARY_DIR}/Doxyfile
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Doxygen documentation in ${CMAKE_BINARY_DIR}/doc/html"
    VERBATIM)
else()
  message(STATUS "Doxygen not found: no target doc")
endif()

add_subdirectory(source/bin)

# Scripts (scripts/): restSubmit, jobs of restG4 and restManager on HTCondor or
# Slurm
install(
  PROGRAMS scripts/restSubmit.py
  DESTINATION bin
  RENAME restSubmit)

# Python module REST (source/python): loads the REST libraries and macros in
# PyROOT; thisREST.sh adds $REST_PATH/python to PYTHONPATH
install(DIRECTORY source/python/REST DESTINATION python)

# Create thisREST.sh
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(thisREST)

# ---------------------------------------------------------------------------
# Summary
# ---------------------------------------------------------------------------
message(STATUS "")
message(STATUS "=== REST ${PROJECT_VERSION} ===")
message(STATUS "  Install : ${CMAKE_INSTALL_PREFIX}")
message(STATUS "  Standard: C++${CMAKE_CXX_STANDARD}")
message(STATUS "  ROOT    : ${ROOT_VERSION}")
message(STATUS "  ${RAW_LIB}: ${${RAW_LIB}}")
message(STATUS "  ${DETECTOR_LIB}: ${${DETECTOR_LIB}}")
message(STATUS "  ${TRACK_LIB}: ${${TRACK_LIB}}")
message(STATUS "  ${GEANT4_LIB}: ${${GEANT4_LIB}}")
message(STATUS "  ${CONNECTORS_LIB}: ${${CONNECTORS_LIB}}")
message(STATUS "  ${HALO_LIB}: ${${HALO_LIB}}")
message(STATUS "  REST_G4 : ${REST_G4}")
message(STATUS "  REST_GARFIELD : ${REST_GARFIELD}")
message(STATUS "  REST_DAQ : ${REST_DAQ}")
message(STATUS "")

# ---------------------------------------------------------------------------
# Compile macros
# ---------------------------------------------------------------------------
file(GLOB_RECURSE MACROS_SOURCE "${CMAKE_SOURCE_DIR}/source/macros/*.C")
file(GLOB_RECURSE MACROS_LIBRARIES
     "${CMAKE_SOURCE_DIR}/libraries/**/macros/*.C")
# The macros of the haloscope library need it (option RestHalo)
if(NOT TARGET ${HALO_LIB})
  list(FILTER MACROS_LIBRARIES EXCLUDE REGEX "/libraries/halo/")
endif()
set(MACROS_PACKAGES "")
if(REST_GARFIELD)
  file(GLOB MACROS_PACKAGES
       "${CMAKE_SOURCE_DIR}/packages/restGarfield/macros/*.C")
endif()
set(ALL_REPOSITORY_MACROS ${MACROS_SOURCE} ${MACROS_LIBRARIES}
                          ${MACROS_PACKAGES})

if(ALL_REPOSITORY_MACROS)
  install(
    FILES ${ALL_REPOSITORY_MACROS}
    DESTINATION macros
    COMPONENT install)

  # The header directories (inc, include) of the sources: not those of the build
  # and install trees in the repository (an installed header, older than the
  # source one, would be found first)
  file(
    GLOB_RECURSE ALL_INC_DIRS
    LIST_DIRECTORIES true
    "${CMAKE_SOURCE_DIR}/source/*" "${CMAKE_SOURCE_DIR}/libraries/*"
    "${CMAKE_SOURCE_DIR}/packages/*")
  list(FILTER ALL_INC_DIRS INCLUDE REGEX "/(inc|include)$")

  # Each macro is compiled in a library (lib<macro>_C.so), without dictionary,
  # and REST_Macros.h declares its functions (REST_*) and global pointers (e.g.
  # _run): restRoot loads the libraries and declares the header, so the macros
  # are available at once without parsing them (nor the headers they include). A
  # dictionary does not work with runtime C++ modules: its rootmap only lists
  # classes, so the functions are not found until it is parsed
  set(MACROS_BUILD_DIR "${CMAKE_BINARY_DIR}/macros_build")
  set(REST_MACROS_CLASSES "")
  set(REST_MACROS_DECLARATIONS "")
  foreach(MACRO_PATH IN LISTS ALL_REPOSITORY_MACROS)
    get_filename_component(MACRO_WE ${MACRO_PATH} NAME_WE)
    set(MACRO_LIB_NAME "${MACRO_WE}_C")

    # Declarations of the macro: functions REST_* and global pointers (type*
    # _name = nullptr) defined at the start of a line
    set_property(
      DIRECTORY
      APPEND
      PROPERTY CMAKE_CONFIGURE_DEPENDS ${MACRO_PATH})
    file(READ ${MACRO_PATH} MACRO_CONTENT)
    set(MACRO_CONTENT "\n${MACRO_CONTENT}")
    string(APPEND REST_MACROS_DECLARATIONS "\n// ${MACRO_WE}.C\n")
    string(REGEX MATCHALL
                 "\n[A-Za-z_][A-Za-z0-9_]*\\* _[A-Za-z0-9_]+ = nullptr"
                 MACRO_GLOBALS "${MACRO_CONTENT}")
    foreach(MACRO_GLOBAL IN LISTS MACRO_GLOBALS)
      string(REGEX REPLACE "^\n([A-Za-z_][A-Za-z0-9_]*)\\* (_[A-Za-z0-9_]+).*"
                           "\\1" MACRO_CLASS "${MACRO_GLOBAL}")
      string(REGEX REPLACE "^\n([A-Za-z_][A-Za-z0-9_]*)\\* (_[A-Za-z0-9_]+).*"
                           "extern \\1* \\2;\n" MACRO_GLOBAL "${MACRO_GLOBAL}")
      list(APPEND REST_MACROS_CLASSES ${MACRO_CLASS})
      string(APPEND REST_MACROS_DECLARATIONS "${MACRO_GLOBAL}")
    endforeach()
    string(
      REGEX
        MATCHALL
        "\n[A-Za-z_][A-Za-z0-9_:<>]*\\*? REST_[A-Za-z0-9_]+\\([^{;]*\\)[ \t\r\n]*{"
        MACRO_FUNCTIONS
        "${MACRO_CONTENT}")
    foreach(MACRO_FUNCTION IN LISTS MACRO_FUNCTIONS)
      if(MACRO_FUNCTION MATCHES "^\n([A-Za-z_][A-Za-z0-9_]*)\\* ")
        list(APPEND REST_MACROS_CLASSES ${CMAKE_MATCH_1})
      endif()
      string(REGEX REPLACE "^\n" "" MACRO_FUNCTION "${MACRO_FUNCTION}")
      string(REGEX REPLACE "\\)[ \t\r\n]*{$" ");\n" MACRO_FUNCTION
                           "${MACRO_FUNCTION}")
      string(APPEND REST_MACROS_DECLARATIONS "${MACRO_FUNCTION}")
    endforeach()

    add_library(${MACRO_LIB_NAME} SHARED ${MACRO_PATH})

    target_include_directories(${MACRO_LIB_NAME} PRIVATE ${ALL_INC_DIRS})

    set_target_properties(${MACRO_LIB_NAME} PROPERTIES LIBRARY_OUTPUT_DIRECTORY
                                                       ${MACROS_BUILD_DIR})

    target_link_libraries(${MACRO_LIB_NAME} PUBLIC ${ROOT_TARGET_LIBRARIES}
                                                   yaml-cpp::yaml-cpp)
    rest_link_registered_libraries(${MACRO_LIB_NAME} ${REST_LIBRARIES})

    install(TARGETS ${MACRO_LIB_NAME} LIBRARY DESTINATION macros
                                              COMPONENT install)
  endforeach()

  # The headers of the namespaces of functions (TRestTools, REST_Units...): a
  # dictionary autoloads classes, not the functions of a namespace (in the
  # prompt or PyROOT "'TRestTools' is not a class, namespace, or enumeration"
  # until its header is parsed). Included if installed (__has_include: the
  # header of a library not built is not)
  set(REST_MACROS_NAMESPACES "")
  foreach(INC_DIR IN LISTS ALL_INC_DIRS)
    file(GLOB INC_HEADERS "${INC_DIR}/*.h")
    foreach(INC_HEADER IN LISTS INC_HEADERS)
      file(READ ${INC_HEADER} INC_TEXT)
      # REST names only: other namespaces (Garfield, CommandLineOptions of
      # restG4...) are in headers of the packages, which need headers not in the
      # include path of restRoot
      if(INC_TEXT MATCHES
         "(^|\n)namespace (TRest|REST_)[A-Za-z0-9_]*[ \t\r\n{]")
        get_filename_component(INC_FILE ${INC_HEADER} NAME)
        string(APPEND REST_MACROS_NAMESPACES
               "#if __has_include(\"${INC_FILE}\")\n"
               "#include \"${INC_FILE}\"\n#endif\n")
      endif()
    endforeach()
  endforeach()

  # Forward declarations of the classes used by pointer
  set(REST_MACROS_FORWARD "")
  list(REMOVE_DUPLICATES REST_MACROS_CLASSES)
  foreach(MACRO_CLASS IN LISTS REST_MACROS_CLASSES)
    string(APPEND REST_MACROS_FORWARD "class ${MACRO_CLASS};\n")
  endforeach()
  file(
    CONFIGURE
    OUTPUT
    ${MACROS_BUILD_DIR}/REST_Macros.h
    CONTENT
    "// Generated by CMake from the macros (lib<macro>_C.so): declared by restRoot\n#include <string>\n\n@REST_MACROS_NAMESPACES@\n@REST_MACROS_FORWARD@@REST_MACROS_DECLARATIONS@"
    @ONLY)
  install(
    FILES ${MACROS_BUILD_DIR}/REST_Macros.h
    DESTINATION macros
    COMPONENT install)
endif()
